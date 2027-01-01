#!/usr/bin/env python3
"""Generate/check Auto-vSoC address-map headers from configs/soc_address_map.json."""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

GEN_VERSION = 1
SYSTEMC_HEADER = "include/infrastructure/soc_address_map_generated.h"


def fail(msg):
    print(f"socmap_gen: error: {msg}", file=sys.stderr)
    raise SystemExit(1)


def safe_under(root, rel):
    root_p = Path(root).resolve()
    path = (root_p / rel).resolve()
    if not path.is_relative_to(root_p):
        fail(f"path escapes allowed directory: {rel}")
    return path


def read_text(path):
    return Path(path).read_text(encoding="utf-8")


def write_text(path, text):
    Path(path).write_text(text, encoding="utf-8")


def load_json(path):
    try:
        return json.loads(read_text(path))
    except json.JSONDecodeError as e:
        fail(f"invalid JSON in {path}: {e}")


def parse_u64(v, field):
    if isinstance(v, int) and v >= 0:
        return v
    if isinstance(v, str):
        try:
            x = int(v, 0)
        except ValueError:
            fail(f"invalid integer for {field}: {v!r}")
        if x < 0:
            fail(f"negative value for {field}")
        return x
    fail(f"invalid type for {field}")


def validate_manifest(map_path, ip_path):
    m = load_json(map_path)
    if not isinstance(m, dict):
        fail("address map root must be an object")
    if m.get("schema_version") != 1:
        fail("unsupported schema_version")
    if not isinstance(m.get("manifest_version"), str) or not m["manifest_version"]:
        fail("missing manifest_version")
    compat = m.get("qemu_compat")
    if not isinstance(compat, dict) or not compat.get("baseline_commit"):
        fail("missing qemu_compat.baseline_commit")
    if "qwp_commit" in compat and (
            not isinstance(compat["qwp_commit"], str)
            or not compat["qwp_commit"].strip()):
        fail("invalid qemu_compat.qwp_commit")
    regions = m.get("regions")
    if not isinstance(regions, list):
        fail("missing regions array")
    ids = {}
    names = set()
    regions_out = []
    for r in regions:
        if not isinstance(r, dict):
            fail("region entry must be an object")
        rid = r.get("id")
        name = r.get("region", r.get("name"))
        if not isinstance(rid, str) or not rid or not isinstance(name, str) or not name:
            fail("region missing id/name")
        if rid in ids or name in names:
            fail(f"duplicate region id/name: {rid}/{name}")
        base = parse_u64(r.get("base"), f"{rid}.base")
        size = parse_u64(r.get("size"), f"{rid}.size")
        if size == 0 or (size & (size - 1)) != 0:
            fail(f"{rid}: size must be power of two")
        if base % size != 0:
            fail(f"{rid}: base not aligned to size")
        if base + size > (1 << 40):
            fail(f"{rid}: exceeds 40-bit address space")
        for other in regions_out:
            if not (base + size <= other["base"] or base >= other["base"] + other["size"]):
                fail(f"region {rid} overlaps {other['id']}")
        for key in ("owner", "cpu_access", "dma_access", "backend"):
            if not isinstance(r.get(key), str) or not r[key]:
                fail(f"{rid}: missing {key}")
        if r.get("backend") == "qemu_ram" and base + size > (1 << 32):
            fail(f"{rid}: qemu_ram backend exceeds 4 GiB capability")
        ids[rid] = r
        names.add(name)
        regions_out.append({"id": rid, "base": base, "size": size, "raw": r})

    ip = load_json(ip_path)
    if not isinstance(ip, dict) or not isinstance(ip.get("groups"), list):
        fail("ip_manifest missing groups array")
    seen_gid = set()
    seen_rp = set()
    for g in ip["groups"]:
        if not isinstance(g, dict):
            fail("ip_manifest group must be object")
        if "mmio_base" in g or "mmio_size" in g:
            fail("ip_manifest entry must not contain mmio_base/mmio_size")
        rid = g.get("region_id")
        if not isinstance(rid, str) or rid not in ids:
            fail(f"ip_manifest references unknown region_id {rid!r}")
        gid = g.get("group_id")
        rpid = g.get("rp_device_id")
        if gid in seen_gid or rpid in seen_rp:
            fail("duplicate group_id/rp_device_id in ip_manifest")
        seen_gid.add(gid)
        seen_rp.add(rpid)
        if not isinstance(gid, int) or not (100 <= gid <= 199):
            fail("group_id outside 100..199")
        if not isinstance(rpid, int) or not (100 <= rpid <= 199):
            fail("rp_device_id outside 100..199")
        for key in ("name", "owner", "qtest_group"):
            if not isinstance(g.get(key), str) or not g[key]:
                fail(f"ip_manifest group missing {key}")
    return m


def manifest_hash(map_path):
    return hashlib.sha256(Path(map_path).read_bytes()).hexdigest()


def render_systemc_header(m, map_path):
    h = manifest_hash(map_path)
    lines = [
        "/* Generated from configs/soc_address_map.json; do not edit by hand. */",
        "#pragma once",
        f'#define AUTOVSOC_SOC_ADDRESS_MAP_MANIFEST_VERSION "{m["manifest_version"]}"',
        f"#define AUTOVSOC_SOC_ADDRESS_MAP_SCHEMA_VERSION {m['schema_version']}",
        f"#define AUTOVSOC_SOC_ADDRESS_MAP_GENERATOR_VERSION {GEN_VERSION}",
        f'#define AUTOVSOC_SOC_ADDRESS_MAP_HASH "{h}"',
        f"#define AUTOVSOC_SOC_ADDRESS_MAP_REGION_COUNT {len(m['regions'])}",
        "",
    ]
    return "\n".join(lines)


def render_qemu_header(m):
    lines = [
        "/* Generated from configs/soc_address_map.json; do not edit by hand. */",
        "#pragma once",
        f'#define AUTOVSOC_MAP_MANIFEST_VERSION "{m["manifest_version"]}"',
        f"#define AUTOVSOC_MAP_GENERATOR_VERSION {GEN_VERSION}",
    ]
    for r in m["regions"]:
        cid = re.sub(r"[^A-Za-z0-9_]", "_", r["id"]).upper()
        base = parse_u64(r["base"], "base")
        size = parse_u64(r["size"], "size")
        lines.append(f"#define AUTOVSOC_MAP_{cid}_BASE 0x{base:x}ULL")
        lines.append(f"#define AUTOVSOC_MAP_{cid}_SIZE 0x{size:x}ULL")
    lines.append("")
    return "\n".join(lines)


def check_qemu(m, qemu_src):
    compat = m["qemu_compat"]
    release_key = "qwp_commit" if compat.get("qwp_commit") else "baseline_commit"
    release_commit = compat[release_key]
    env_release = os.environ.get("QEMU_RELEASE_COMMIT", "").strip()
    if env_release and env_release != release_commit:
        fail(f"QEMU_RELEASE_COMMIT {env_release} != manifest {release_key} "
             f"{release_commit}")
    header_rel = compat.get("qemu_constants_header")
    if not header_rel:
        fail("manifest missing qemu_compat.qemu_constants_header")
    qemu_p = Path(qemu_src).resolve()
    if not qemu_p.is_dir():
        fail(f"QEMU checkout not found: {qemu_src}")
    try:
        rev = subprocess.check_output(
            ["git", "-C", str(qemu_p), "rev-parse", "HEAD"], text=True).strip()
    except (OSError, subprocess.CalledProcessError) as e:
        fail(f"cannot read QEMU checkout revision: {e}")
    if rev != release_commit:
        fail(f"QEMU checkout commit {rev} != manifest {release_key} "
             f"{release_commit}")
    header = safe_under(qemu_p, header_rel)
    if not header.is_file():
        fail(f"QEMU constants header not found: {header}")
    text = read_text(header)
    vals = {}
    for name, val in re.findall(
            r"^#define\s+(\w+)\s+\(?\s*(0x[0-9a-fA-F]+|\d+)", text, re.M):
        try:
            vals[name] = int(val, 0)
        except ValueError:
            pass
    for r in m["regions"]:
        const = r.get("qemu_constant")
        if not const:
            continue
        if const not in vals:
            fail(f"QEMU constant {const} not found in pinned checkout")
        if vals[const] != parse_u64(r["base"], "base"):
            fail(f"{r['id']}: manifest base does not match QEMU {const}")
    qemu_map = safe_under(qemu_p, "include/hw/arm/autovsoc/autovsoc-v1-map.h")
    map_verified = True
    if qemu_map.is_file():
        if read_text(qemu_map) != render_qemu_header(m):
            fail("QEMU generated map header differs from manifest")
    elif compat.get("qwp_commit"):
        fail("QEMU generated map header missing at release commit: "
             "include/hw/arm/autovsoc/autovsoc-v1-map.h")
    else:
        print("socmap_gen: WARNING: QEMU generated map header absent at "
              "baseline checkout: include/hw/arm/autovsoc/autovsoc-v1-map.h",
              file=sys.stderr)
        map_verified = False
    return map_verified


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--map", default="configs/soc_address_map.json")
    ap.add_argument("--ip-manifest", default="configs/ip_manifest.json")
    ap.add_argument("--out-systemc", default=SYSTEMC_HEADER)
    ap.add_argument("--out-qemu", default=None)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--qemu-src", default=os.environ.get("QEMU_CHECKOUT", ""))
    ap.add_argument("--require-qemu", action="store_true")
    args = ap.parse_args()
    cwd = Path.cwd().resolve()
    map_path = safe_under(cwd, args.map)
    ip_path = safe_under(cwd, args.ip_manifest)
    out_sc = safe_under(cwd, args.out_systemc)
    m = validate_manifest(map_path, ip_path)
    expected = render_systemc_header(m, map_path)
    if args.out_qemu:
        write_text(safe_under(cwd, args.out_qemu), render_qemu_header(m))
    if args.check:
        if not out_sc.is_file():
            fail(f"generated header missing: {out_sc}")
        if read_text(out_sc) != expected:
            fail(f"generated header is stale: {out_sc}; rerun tools/socmap_gen.py")
        if args.qemu_src:
            map_verified = check_qemu(m, args.qemu_src)
            if map_verified:
                print("socmap_gen: manifests/generated headers and QEMU checkout OK")
            else:
                print("socmap_gen: manifests/generated headers and QEMU constants OK "
                      "(QEMU generated map header NOT verified)")
        elif args.require_qemu:
            fail("QEMU checkout path required via --qemu-src or QEMU_CHECKOUT")
        else:
            print("socmap_gen: WARNING: QEMU checkout check skipped; release gate "
                  "NOT verified (set QEMU_CHECKOUT/--qemu-src)", file=sys.stderr)
            print("socmap_gen: manifests/generated headers OK "
                  "(QEMU checkout NOT verified)")
    else:
        write_text(out_sc, expected)
        print(f"socmap_gen: wrote {out_sc}")


if __name__ == "__main__":
    main()
