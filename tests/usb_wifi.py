"""Simulate the USB setup protocol without a serial device."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import sys
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import wifi

network = {"ssid": "Café+2.4G", "open": False, "rssi": -45}


class Port:
    def __init__(self):
        self.sent = []
        self.replies = iter([
            {"phase": "scanning"},
            {"phase": "ready", "networks": []},
            {"phase": "scanning"},
            {"phase": "ready", "networks": [network]},
            {"phase": "joining"},
            {"phase": "failed", "error": "Authentication failed", "networks": [network]},
            {"phase": "joining"},
            {"phase": "connected", "address": "192.0.2.42", "target": network["ssid"]},
        ])
        self.first = True

    def write(self, line):
        assert line.startswith(b"FINDER ")
        self.sent.append(json.loads(line[7:]))

    def readline(self):
        if self.first:
            self.first = False
            return b"Admin: admin   Device password: simulated-secret\n"
        return b"FINDER " + json.dumps(next(self.replies)).encode() + b"\n"


port = Port()
output = StringIO()
with patch.object(wifi.time, "sleep"), patch("builtins.input", side_effect=["r", "1", "1"]), \
        patch.object(wifi, "getpass", side_effect=["bad-example", "good-example"]), redirect_stdout(output):
    wifi.configure(port)
assert [msg["op"] for msg in port.sent] == ["setup", "status", "scan", "status", "wifi", "status", "wifi", "status"]
assert port.sent[-2] == {"op": "wifi", "ssid": network["ssid"], "pass": "good-example"}
assert "Authentication failed" in output.getvalue() and "http://192.0.2.42/" in output.getvalue()
assert not any(text in output.getvalue() for text in ["simulated-secret", "bad-example", "good-example"])
print("USB Wi-Fi wizard test passed")

# Old firmware reports a generic scan failure. Retry once and allow a Mac
# remembered SSID to be submitted even when both scans failed.
port = Port()
failure = {"phase": "ready", "error": "Scan failed", "networks": []}
port.replies = iter([failure, failure, {"phase": "joining"},
                     {"phase": "connected", "target": "Café + 2G", "address": "192.0.2.26"}])
output = StringIO()
with patch.object(wifi.time, "sleep"), patch.object(wifi.sys, "platform", "darwin"), \
        patch.object(wifi.subprocess, "check_output", side_effect=[
            "Hardware Port: Wi-Fi\nDevice: en1\n",
            "Preferred networks on en1:\n\tCafé + 2G\n"]), \
        patch("builtins.input", side_effect=["m", "1"]), \
        patch.object(wifi, "getpass", return_value="sample-only"), redirect_stdout(output):
    wifi.configure(port)
assert [msg["op"] for msg in port.sent] == ["setup", "scan", "wifi", "status"]
assert port.sent[2]["ssid"] == "Café + 2G"
assert "sample-only" not in output.getvalue() and "192.0.2.26" in output.getvalue()

# After firmware-level retries, don't loop. Manual entry also works for visible networks.
port = Port()
port.replies = iter([dict(failure, scanAttempts=3),
                     {"phase": "connected", "target": "Home", "address": "192.0.2.27"}])
with patch.object(wifi.time, "sleep"), patch("builtins.input", side_effect=["h", "Home"]), \
        patch.object(wifi, "getpass", return_value="sample-only"), redirect_stdout(StringIO()):
    wifi.configure(port)
assert [msg["op"] for msg in port.sent] == ["setup", "wifi"]
assert port.sent[-1]["ssid"] == "Home"
print("Wi-Fi scan recovery tests passed")
