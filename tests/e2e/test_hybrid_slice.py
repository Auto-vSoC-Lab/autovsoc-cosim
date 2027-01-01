#!/usr/bin/env python3
"""Phase 5.5 bootable hybrid slice host harness.

The harness only boots QEMU with bare-metal AArch64 firmware, starts the
SystemC co-sim process, waits for guest-reported serial markers, and
collects results. It never performs guest driver MMIO/DMA operations.
"""
import argparse
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def find_repo_root():
    return Path(__file__).resolve().parents[2]


def run_scenario(qemu, sc_bin, fw, config_dir, mode, timed, timeout):
    tmp = Path(tempfile.mkdtemp(prefix="autovsoc-slice-"))
    sock = tmp / "rport.sock"
    uart = tmp / "uart.log"
    mode_file = tmp / "mode.bin"
    # Mode at DRAM 0x80000000, reset stage (0) at 0x80000004.
    mode_file.write_bytes(bytes([mode & 0xFF, 0, 0, 0, 0, 0, 0, 0]))
    qemu_args = [
        qemu,
        "-machine", f"autovsoc-v1,rport-socket={sock}",
        "-display", "none",
        "-monitor", "none",
        "-serial", f"file:{uart}",
        "-serial", "null",
        "-accel", "tcg",
        "-device", f"loader,file={fw},addr=0x01000000,force-raw=on",
        "-device", f"loader,file={mode_file},addr=0x80000000,force-raw=on",
    ]
    env = os.environ.copy()
    env["AUTOVSOC_CONFIG_DIR"] = str(config_dir)
    env["AUTOVSOC_PROFILE"] = "timed" if timed else "functional"
    env["AUTOVSOC_CACHE_VISIBILITY_MODE"] = "simulation"

    qproc = subprocess.Popen(
        qemu_args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
        text=True, start_new_session=True)
    scproc = None
    try:
        deadline = time.time() + 5.0
        while time.time() < deadline and not sock.exists():
            if qproc.poll() is not None:
                raise RuntimeError(
                    f"QEMU exited early: {qproc.stderr.read()}")
            time.sleep(0.02)
        if not sock.exists():
            raise RuntimeError("QEMU rport socket was not created")
        scproc = subprocess.Popen(
            [str(sc_bin), str(sock)], env=env,
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
            text=True, start_new_session=True)

        result = None
        deadline = time.time() + timeout
        while time.time() < deadline:
            if uart.exists():
                text = uart.read_text(encoding="utf-8", errors="replace")
                if "SLICE_RESULT FAIL" in text:
                    result = text
                    break
                if "SLICE_RESULT PASS" in text:
                    result = text
                    break
            if qproc.poll() is not None:
                break
            time.sleep(0.05)
        text = uart.read_text(encoding="utf-8", errors="replace") \
            if uart.exists() else ""
        if result is None:
            qrc = qproc.poll()
            src = scproc.poll() if scproc is not None else None
            qerr = qproc.stderr.read() if qrc is not None else ""
            scerr = (scproc.stderr.read()
                     if scproc is not None and src is not None else "")
            raise RuntimeError(
                f"guest result timeout; uart={text!r} qemu_rc={qrc!r} "
                f"cosim_rc={src!r} qemu={qerr!r} cosim={scerr[-2000:]!r}")
        if "SLICE_RESULT FAIL" in text:
            raise RuntimeError(f"guest reported FAIL:\n{text}")
        return text
    finally:
        for proc in (scproc, qproc):
            if proc is None:
                continue
            try:
                os.killpg(proc.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        for proc in (scproc, qproc):
            if proc is None:
                continue
            try:
                proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                proc.wait(timeout=2)
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    root = find_repo_root()
    ap = argparse.ArgumentParser()
    ap.add_argument("--qemu", default=os.environ.get("QEMU_BIN"))
    ap.add_argument("--cosim",
                    default=os.environ.get("AUTOVSOC_SC_BIN",
                                           str(root / "build/autovsoc-cosim")))
    ap.add_argument("--firmware",
                    default=os.environ.get(
                        "AUTOVSOC_SLICE_FW",
                        str(root / "firmware/hybrid_slice/build/fw.bin")))
    ap.add_argument("--config-dir", default=str(root / "configs"))
    ap.add_argument("--timeout", type=float, default=20.0)
    ap.add_argument("--manifest", default=None)
    ap.add_argument("--repeat", type=int, default=2)
    args = ap.parse_args()
    if args.repeat < 1:
        ap.error("--repeat must be >= 1")

    if not args.qemu:
        sys.exit("test_hybrid_slice: set QEMU_BIN or pass --qemu")
    qemu = Path(args.qemu)
    sc_bin = Path(args.cosim)
    fw = Path(args.firmware)
    config_dir = Path(args.config_dir)
    for label, p in (("QEMU", qemu), ("cosim", sc_bin), ("firmware", fw)):
        if not p.exists():
            sys.exit(f"test_hybrid_slice: missing {label}: {p}")

    functional_markers = [
        "GUEST_HSM_VERSION=0x0000000000010000",
        "SMMU_BYPASS_READY",
        "LDC_JOB_OK",
        "SIP_JOB_OK",
        "ISP_BYPASS_OK",
        "SMMU_FAULT_SNAPSHOT_OK",
        "SMMU_NONIDENTITY_OK",
        "SMMU_TLB_INVALIDATION_OK",
        "SMMU_INV_ERROR_PATHS_OK",
        "SMMU_FAULT_NOSIDE_EFFECT_OK",
        "GUEST_IRQ_OK",
    ]
    timed_markers = [
        "ASYNC_TIMED_PROGRESS_OK",
        "APP_RESET_TRIGGER",
        "RESET_CANCEL_OK",
        "POST_RESET_OK",
    ]

    results = []
    for name, mode, timed, markers in (
            ("functional", 0, False, functional_markers),
            ("timed_reset", 1, True, timed_markers)):
        runs = []
        for idx in range(1, args.repeat + 1):
            text = run_scenario(
                str(qemu), sc_bin, fw, config_dir, mode, timed,
                args.timeout)
            missing = [m for m in markers + ["SLICE_RESULT PASS"]
                       if m not in text]
            if missing:
                raise RuntimeError(
                    f"{name} run {idx} missing markers {missing}:\n{text}")
            if runs and text != runs[0]:
                raise RuntimeError(
                    f"{name} repeatability mismatch on run {idx}:\n"
                    f"{runs[0]}\n---\n{text}")
            runs.append(text)
        results.append({
            "scenario": name,
            "profile": "timed" if timed else "functional",
            "runs": args.repeat,
            "guest_markers": markers,
            "result": "PASS",
        })
        print(f"{name}: PASS ({args.repeat} deterministic runs)")

    manifest = {
        "slice": "phase5.5",
        "result": "PASS",
        "profile_modes": ["functional", "timed"],
        "cpu_memory_mode": "qemu_direct",
        "cache_visibility_mode": "simulation",
        "cache_maintenance_modeled": False,
        "cache_maintenance_policy":
            "simulation semantics; no hardware cache coherency claim",
        "qwp_gates": {
            "QWP-1": "passed (guest 32/64-bit pair MMIO, requester_id isolation)",
            "QWP-4": "passed (pre-translated/direct master_id=0 route)",
            "QWP-2": "not required (legacy dev500 completion IRQ + polling)",
            "QWP-3": "not required (legacy dev90 reset)",
        },
        "enabled_slice_devices": ["HSM/SIP", "ISP", "LDC", "SystemC SMMU MMIO",
                                  "AP GICv3 IRQ route"],
        "guest_irq_mode": "legacy dev500 8-wire ISP completion IRQ",
        "known_bypasses": [
            "CPU direct RAM/fetch bypasses SystemC (qemu_direct)",
            "no hardware cache coherency modeled",
        ],
        "qemu": subprocess.run(
            [str(qemu), "--version"], capture_output=True, text=True,
            check=False).stdout.splitlines()[0:1],
        "cosim_binary": str(sc_bin),
        "firmware": str(fw),
        "scenarios": results,
    }
    if args.manifest:
        Path(args.manifest).write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
