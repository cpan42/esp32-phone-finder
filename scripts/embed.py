"""Compile the offline web app into flash with the firmware."""
from pathlib import Path

html = Path("web/index.html").read_text(encoding="utf-8")
assert ')FINDER"' not in html
header = Path("include/ui.generated.h")
content = '#pragma once\nstatic const char UI[] PROGMEM = R"FINDER(' + html + ')FINDER";\n'
if not header.exists() or header.read_text(encoding="utf-8") != content:
    header.write_text(content, encoding="utf-8")
