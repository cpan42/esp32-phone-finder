"""Compile the offline web app into flash with the firmware."""
import base64
import json
from pathlib import Path

html = Path("web/index.html").read_text(encoding="utf-8")
icon = base64.b64encode(Path("assets/icon.svg").read_bytes()).decode("ascii")
translations = json.loads(Path("web/zh.json").read_text(encoding="utf-8"))
messages = json.dumps(translations, ensure_ascii=False, separators=(",", ":"))
assert "/* translations */{}" in html and "../assets/icon.svg" in html
html = html.replace("../assets/icon.svg", "data:image/svg+xml;base64," + icon)
html = html.replace("/* translations */{}", messages.replace("<", r"\u003c"))
assert ')FINDER"' not in html
header = Path("include/ui.generated.h")
content = '#pragma once\nstatic const char UI[] PROGMEM = R"FINDER(' + html + ')FINDER";\n'
if not header.exists() or header.read_text(encoding="utf-8") != content:
    header.write_text(content, encoding="utf-8")
