"""Offline regression coverage for the pinned PDFium downloader."""
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
from urllib.error import HTTPError

spec = importlib.util.spec_from_file_location("fetch_pdfium", Path(__file__).resolve().parents[2]/"scripts/fetch-pdfium-sdk.py")
sdk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sdk)

class DownloadTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)/"sdk"
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w:gz") as archive:
            for name in ("include/fpdf_edit.h", "include/fpdfview.h", "lib/libpdfium.so", "LICENSE"):
                data = b"synthetic test only"
                entry = tarfile.TarInfo(name)
                entry.size = len(data)
                archive.addfile(entry, io.BytesIO(data))
        self.payload = stream.getvalue()
        self.url = "https://github.com/"+sdk.REPO+"/releases/download/chromium%2F8179/pdfium-linux-x64.tgz"
        self.meta = {"tag_name": sdk.TAG, "immutable": True, "id": 1,
                     "assets": [{"id": 2, "name": "pdfium-linux-x64.tgz",
                                 "browser_download_url": self.url, "size": len(self.payload),
                                 "digest": "sha256:"+hashlib.sha256(self.payload).hexdigest()}]}
        self.requests = []

    def execute(self, outcomes):
        outcomes = iter(outcomes)
        def fetch(request, timeout):
            self.requests.append(request)
            if request.full_url.startswith("https://api.github.com/"):
                return io.BytesIO(json.dumps(self.meta).encode())
            outcome = next(outcomes)
            if isinstance(outcome, Exception):
                raise outcome
            return io.BytesIO(outcome)
        with patch.object(sys, "argv", ["fetch", "linux", str(self.root)]), \
             patch.dict(sdk.os.environ, {"GH_TOKEN": "synthetic-token"}), \
             patch.object(sdk.urllib.request, "urlopen", side_effect=fetch), \
             patch.object(sdk.time, "sleep"):
            sdk.main()

    def error(self, code):
        return HTTPError(self.url, code, "synthetic", {}, None)

    def test_expired_redirect_retry(self):
        self.execute([self.error(618), self.payload])
        self.assertTrue((self.root/"verified-source.json").is_file())
        self.assertEqual(len(self.requests), 3)
        self.assertNotEqual(self.requests[1].full_url, self.requests[2].full_url)
        self.assertEqual(self.requests[0].get_header("Authorization"), "Bearer synthetic-token")
        for request in self.requests[1:]:
            self.assertTrue(request.full_url.startswith(self.url+"?"))
            self.assertIsNone(request.get_header("Authorization"))

    def test_bad_digest_blocks_extraction(self):
        with self.assertRaisesRegex(RuntimeError, "digest or length mismatch"):
            self.execute([b"tampered"])
        self.assertFalse(self.root.exists())

    def test_permanent_failure_no_retry(self):
        with self.assertRaises(HTTPError):
            self.execute([self.error(404)])
        self.assertEqual(len(self.requests), 2)
        self.assertFalse(self.root.exists())

    def test_retry_limit(self):
        with self.assertRaises(HTTPError):
            self.execute([self.error(618)]*4)
        self.assertEqual(len(self.requests), 5)
        self.assertFalse(self.root.exists())

if __name__ == "__main__":
    unittest.main()
