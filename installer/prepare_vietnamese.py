#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Normalize the installer translation and validate its visible Vietnamese text."""
import argparse
from pathlib import Path
import re
import unicodedata

ROOT = Path(__file__).resolve().parent

def normalize(raw):
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        text = raw.decode("cp1258")
    text = unicodedata.normalize("NFC", text)
    if "\ufffd" in text or "\x00" in text:
        raise ValueError("Invalid translation characters")
    for key, expected in (
        ("LanguageName", "Tiếng Việt"),
        ("SetupAppTitle", "Cài đặt"),
        ("ButtonInstall", "&Cài đặt"),
        ("ButtonFinish", "&Hoàn tất"),
    ):
        if not re.search(r"^" + key + "=" + re.escape(expected) + r"\s*$", text, re.M):
            raise ValueError("Unexpected Vietnamese translation: " + key)
    text, n = re.subn(r"^LanguageCodePage=\d+\s*$", "LanguageCodePage=0\n", text, flags=re.M)
    if n != 1:
        raise ValueError("Missing or duplicate LanguageCodePage")
    return text

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    sample = ("LanguageName=Tiếng Việt\nLanguageCodePage=1258\n"
              "SetupAppTitle=Cài đặt\nButtonInstall=&Cài đặt\nButtonFinish=&Hoàn tất\n")
    assert "LanguageCodePage=0" in normalize(sample.encode("utf-8"))
    assert normalize(sample.encode("utf-8")) == normalize(
        unicodedata.normalize("NFD", sample).encode("utf-8-sig"))
    for name in ("DungOffice.iss", "thong-tin.txt"):
        raw = (ROOT / name).read_bytes()
        if not raw.startswith(b"\xef\xbb\xbf"):
            raise ValueError(name + " requires UTF-8 BOM")
        text = raw.decode("utf-8-sig")
        if "\ufffd" in text or "Nếu thu phí" in text:
            raise ValueError("Invalid or stale installer text: " + name)
    iss = (ROOT / "DungOffice.iss").read_text(encoding="utf-8-sig")
    wizard = iss.split("procedure InitializeWizard;", 1)[1].split(
        "function ShouldSkipPage", 1)[0]
    for marker in ("Notice :=", "DỮ LIỆU RIÊNG", "Hồ Ngọc Đức",
                   "Giấy phép:", "GPL-2.0.txt", "GPL-3.0.txt",
                   "DictPage.RichEditViewer.Text := Notice;",
                   "NormalizeNotice(DictPage.RichEditViewer.Text)",
                   "DICTIONARY_NOTICE_UNICODE_OK"):
        if marker not in wizard:
            raise ValueError("Missing Unicode dictionary notice safeguard: " + marker)
    if not re.search(r"CreateOutputMsgMemoPage\([\s\S]*?,\s*''\);", wizard):
        raise ValueError("Dictionary notice must not pass Unicode via AnsiString")
    if not args.self_test:
        path = ROOT / "Vietnamese.isl"
        text = normalize(path.read_bytes())
        path.write_bytes(text.encode("utf-8-sig"))
        print("PASS Vietnamese.isl: Unicode UTF-8 BOM, NFC, codepage 0")
    print("PASS installer Vietnamese text and encoding")

if __name__ == "__main__":
    main()
