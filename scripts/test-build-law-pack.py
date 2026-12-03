#!/usr/bin/env python3
"""Offline unit tests; synthetic PDF bytes never distributed as a law pack."""
import contextlib
import hashlib
import importlib.util
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from zipfile import ZipFile

SPEC = importlib.util.spec_from_file_location("law_pack", Path(__file__).with_name("build-law-pack.py"))
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)

class LawPackTests(unittest.TestCase):
    def run_generator(self, dest, **kwargs):
        with patch.object(sys, "argv", ["build-law-pack.py", str(dest)]), contextlib.redirect_stdout(io.StringIO()):
            MODULE.main()

    def test_pack_and_hashes(self):
        with tempfile.TemporaryDirectory() as root:
            dest = Path(root) / "pack.zip"
            fixture = b"%PDF-1.4\nsynthetic test only\n%%EOF\n"
            with patch.object(MODULE, "fetch", return_value=fixture):
                self.run_generator(dest)
            with ZipFile(dest) as z:
                self.assertIsNone(z.testzip())
                manifest = json.loads(z.read("manifest.json"))
                self.assertEqual(manifest["id"], "kho-luat-offline")
                sources = json.loads(z.read("sources.json"))
                self.assertEqual(len(sources), len(MODULE.SOURCES))
                for source in sources:
                    self.assertEqual(source["sha256"], hashlib.sha256(z.read(source["path"])).hexdigest())
            original = dest.read_bytes()
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.run_generator(dest)
            self.assertEqual(dest.read_bytes(), original)

    def test_failure_never_publishes_partial_pack(self):
        with tempfile.TemporaryDirectory() as root:
            dest = Path(root) / "pack.zip"
            with patch.object(MODULE, "fetch", side_effect=[b"%PDF-1.4\n%%EOF", OSError("network")]):
                with self.assertRaises(OSError):
                    self.run_generator(dest)
            self.assertFalse(dest.exists())

    def test_pack_limit(self):
        with tempfile.TemporaryDirectory() as root:
            dest = Path(root) / "pack.zip"
            with patch.object(MODULE, "PACK_LIMIT", 1024*1024+5), patch.object(MODULE, "fetch", return_value=b"123456"):
                with self.assertRaises(ValueError):
                    self.run_generator(dest)
            self.assertFalse(dest.exists())

if __name__ == "__main__":
    unittest.main()
