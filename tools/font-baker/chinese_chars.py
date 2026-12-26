#!/usr/bin/env python3
# ProsperoStore - Characters the Simplified Chinese font must cover.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""Print the characters the Simplified Chinese face needs.

That is the Chinese column of src/core/i18n_strings.cpp, the language's own name, and
every character in GB2312 (6763 Hanzi plus its punctuation and symbols). Feed the output
to font-baker --chars so the store's sentences and any Chinese written by an app's
developer draw without falling back to '?'.
"""

import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("check_i18n", ROOT / "tools" / "check-i18n.py")
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

chars = set("简体中文")
for row in check.table_rows():
    chars.update(row[8])

for high in range(0xA1, 0xF8):
    for low in range(0xA1, 0xFF):
        try:
            chars.add(bytes((high, low)).decode("gb2312"))
        except UnicodeDecodeError:
            pass

print("".join(sorted(chars)))
