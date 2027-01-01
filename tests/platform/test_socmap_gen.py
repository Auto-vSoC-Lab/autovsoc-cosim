#!/usr/bin/env python3
"""Unit tests for tools/socmap_gen.py release checkout drift checks."""
import contextlib
import importlib.util
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
_spec = importlib.util.spec_from_file_location(
    "socmap_gen", REPO / "tools" / "socmap_gen.py")
socmap_gen = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(socmap_gen)

BASELINE = "1" * 40
RELEASE = "2" * 40
CONSTANTS_HEADER = "include/hw/arm/autovsoc/autovsoc-v1.h"
MAP_HEADER = "include/hw/arm/autovsoc/autovsoc-v1-map.h"


def manifest_for(baseline, release):
    compat = {
        "baseline_commit": baseline,
        "qemu_constants_header": CONSTANTS_HEADER,
    }
    if release is not None:
        compat["qwp_commit"] = release
    return {
        "manifest_version": "1",
        "qemu_compat": compat,
        "regions": [{
            "id": "boot_rom",
            "region": "Boot ROM",
            "base": "0x0",
            "size": "0x80000",
            "qemu_constant": "AUTOVSOC_V1_BOOT_ROM_BASE",
        }],
    }


def write_checkout(root, m, write_map=True):
    header = root / CONSTANTS_HEADER
    header.parent.mkdir(parents=True)
    header.write_text("#define AUTOVSOC_V1_BOOT_ROM_BASE 0x0\n",
                      encoding="utf-8")
    if write_map:
        (root / MAP_HEADER).write_text(
            socmap_gen.render_qemu_header(m), encoding="utf-8")


def invoke_check_qemu(m, root, head, env=None):
    out, err = io.StringIO(), io.StringIO()
    with mock.patch.dict(socmap_gen.os.environ, env or {}, clear=True), \
            mock.patch.object(socmap_gen.subprocess, "check_output",
                              return_value=head + "\n"), \
            contextlib.redirect_stdout(out), \
            contextlib.redirect_stderr(err):
        try:
            verified = socmap_gen.check_qemu(m, str(root))
            code = 0
        except SystemExit as e:
            verified = None
            code = e.code
    return code, verified, out.getvalue(), err.getvalue()


def write_workspace(root):
    configs = root / "configs"
    configs.mkdir()
    m = manifest_for(BASELINE, None)
    m.update({
        "schema_version": 1,
        "manifest_version": "1",
    })
    m["regions"][0].update({
        "kind": "rom",
        "owner": "qemu",
        "cpu_access": "ro",
        "dma_access": "ro",
        "backend": "qemu_rom",
        "security_policy": "secure",
        "reset_policy": "persistent",
        "mapping_owner": "qemu_machine",
    })
    map_path = configs / "soc_address_map.json"
    map_path.write_text(json.dumps(m, indent=2) + "\n", encoding="utf-8")
    ip_path = configs / "ip_manifest.json"
    ip_path.write_text(json.dumps({
        "schema_version": 1,
        "manifest_version": "1",
        "groups": [],
    }) + "\n", encoding="utf-8")
    loaded = socmap_gen.validate_manifest(map_path, ip_path)
    out = root / socmap_gen.SYSTEMC_HEADER
    out.parent.mkdir(parents=True)
    out.write_text(socmap_gen.render_systemc_header(loaded, map_path),
                   encoding="utf-8")


@contextlib.contextmanager
def chdir(path):
    old = os.getcwd()
    os.chdir(path)
    try:
        yield
    finally:
        os.chdir(old)


class SocmapGenReleaseCheckTest(unittest.TestCase):
    def test_release_commit_checked_instead_of_baseline(self):
        m = manifest_for(BASELINE, RELEASE)
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            write_checkout(root, m)
            code, _, _, err = invoke_check_qemu(m, root, BASELINE)
            self.assertEqual(code, 1)
            self.assertIn("qwp_commit", err)
            code, verified, _, err = invoke_check_qemu(m, root, RELEASE)
            self.assertEqual(code, 0, err)
            self.assertTrue(verified)

    def test_baseline_fallback_without_qwp_commit(self):
        m = manifest_for(BASELINE, None)
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            write_checkout(root, m)
            code, _, _, err = invoke_check_qemu(m, root, BASELINE)
            self.assertEqual(code, 0, err)
            code, _, _, err = invoke_check_qemu(m, root, RELEASE)
            self.assertEqual(code, 1)
            self.assertIn("baseline_commit", err)

    def test_release_missing_generated_map_header_fails(self):
        m = manifest_for(BASELINE, RELEASE)
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            write_checkout(root, m, write_map=False)
            code, _, _, err = invoke_check_qemu(m, root, RELEASE)
            self.assertEqual(code, 1)
            self.assertIn("autovsoc-v1-map.h", err)

    def test_baseline_missing_generated_map_header_reported(self):
        m = manifest_for(BASELINE, None)
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            write_checkout(root, m, write_map=False)
            code, verified, _, err = invoke_check_qemu(m, root, BASELINE)
            self.assertEqual(code, 0, err)
            self.assertFalse(verified)
            self.assertIn("autovsoc-v1-map.h", err)

    def test_env_release_commit_mismatch_fails(self):
        m = manifest_for(BASELINE, RELEASE)
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            write_checkout(root, m)
            code, _, _, err = invoke_check_qemu(
                m, root, RELEASE, {"QEMU_RELEASE_COMMIT": BASELINE})
            self.assertEqual(code, 1)
            self.assertIn("QEMU_RELEASE_COMMIT", err)
            code, _, _, err = invoke_check_qemu(
                m, root, RELEASE, {"QEMU_RELEASE_COMMIT": RELEASE})
            self.assertEqual(code, 0, err)

    def run_main(self, argv, root):
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(sys, "argv", ["socmap_gen.py"] + argv), \
                mock.patch.dict(socmap_gen.os.environ, {}, clear=True), \
                contextlib.redirect_stdout(out), \
                contextlib.redirect_stderr(err), chdir(root):
            try:
                socmap_gen.main()
                code = 0
            except SystemExit as e:
                code = e.code
        return code, out.getvalue(), err.getvalue()

    def test_check_without_qemu_marks_not_verified(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            write_workspace(root)
            code, out, err = self.run_main(["--check"], root)
            self.assertEqual(code, 0, err)
            self.assertIn("QEMU checkout NOT verified", out)
            self.assertIn("WARNING", err)

    def test_check_require_qemu_fails_without_checkout(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            write_workspace(root)
            code, _, err = self.run_main(["--check", "--require-qemu"], root)
            self.assertEqual(code, 1)
            self.assertIn("required", err)


if __name__ == "__main__":
    unittest.main()
