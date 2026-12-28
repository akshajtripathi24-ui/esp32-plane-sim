"""Rebuilds firmware/PlaneSim/page.h from page.html (run it after editing the game page)."""
import os
d = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "firmware", "PlaneSim")
html = open(os.path.join(d, "page.html"), encoding="utf-8").read()
assert ')PAGE"' not in html, "page.html must not contain )PAGE\""
open(os.path.join(d, "page.h"), "w", encoding="utf-8", newline="\n").write(
    '// The game page served by the ESP32-S3 (edit page.html, then regenerate this file with tools/make_page_h.py).\n'
    '#pragma once\n#include <pgmspace.h>\nconst char PAGE_HTML[] PROGMEM = R"PAGE(' + html + ')PAGE";\n')
print("page.h rebuilt:", len(html), "bytes of game page")
