"""Check a local finder over HTTP. Do not save login data or print phone names."""
import base64
import getpass
import http.client
import ipaddress
import json
import sys
import time
from urllib.parse import urlencode


def request(host, auth, fields=None):
    client = http.client.HTTPConnection(host, timeout=5)
    headers = {"Authorization": auth, "Connection": "close"}
    try:
        if fields is None:
            client.request("GET", "/api/state", headers=headers)
        else:
            headers.update({"X-Finder": "1", "Content-Type": "application/x-www-form-urlencoded"})
            client.request("POST", "/api/change", urlencode(fields), headers)
        response = client.getresponse()
        if response.status == 401:
            raise ValueError("Login failed. Enter the ATOM Lite device password.")
        data = response.read(16384)
        if response.status != 200:
            raise ValueError(f"Hub returned HTTP {response.status}. Check for active pairing or a pending notification.")
        return json.loads(data) if fields is None else None
    finally:
        client.close()


def result(phone):
    if phone["pending"]:
        return "Sending…"
    code = phone["result"]
    if not code:
        return "No notifications since startup"
    text = {200: "Accepted by Bark", -1: "Network or TLS failure", -2: "Invalid Bark response",
            -3: "Wi-Fi disconnected", -4: "Queue full"}.get(code, f"HTTP {code}")
    return f"{text} ({phone['age']} s ago)"


def show(state):
    rf = state["rf"]
    print("Uptime", state["uptime"], "s, Wi-Fi", state["rssi"], "dBm, last RF signal",
          "None" if rf < 0 else f"{rf} s ago")
    for p in state["phones"]:
        print("  Phone", p["id"] + 1, "Paired" if p["paired"] else "Unpaired", result(p))


def diagnose(host):
    password = getpass.getpass("Device admin password (hidden) > ")
    auth = "Basic " + base64.b64encode(("admin:" + password).encode()).decode()
    del password
    before = request(host, auth)
    show(before)
    if before["setup"]:
        return print("Hub in setup mode. Check whether the case presses the front button.")
    if before["learning"] >= 0:
        return print("Ringing is paused during pairing. Try again in 30 seconds.")
    paired = [p for p in before["phones"] if p["paired"]]
    if not paired:
        return print("No paired phones. Check pairing on the dashboard.")
    input("Release the button for 3 seconds, press it once near the hub, then press Enter.")
    for delay in (1, 5):
        time.sleep(delay)
        after = request(host, auth)
        show(after)
    if after["uptime"] < before["uptime"]:
        return print("Hub restarted during this check. Inspect the power supply, reset button and case.")
    if len(paired) != 1:
        return
    target = paired[0]["id"]
    if input("If phone %d did not ring, enter y for one full-volume test or press Enter to skip > " %
             (target + 1)).strip().lower() != "y":
        return
    if after["revision"] != before["revision"]:
        return print("Settings changed. Test canceled.")
    request(host, auth, {"op": "test", "id": target, "revision": before["revision"]})
    for _ in range(6):
        time.sleep(2)
        state = request(host, auth)
        if not any(p["pending"] for p in state["phones"]):
            break
    show(state)


if __name__ == "__main__":
    try:
        host = sys.argv[1] if len(sys.argv) > 1 else "phone-finder.local"
        if host != "phone-finder.local" and not ipaddress.IPv4Address(host).is_private:
            sys.exit("Use the local IPv4 address of the hub.")
        diagnose(host)
    except (OSError, http.client.HTTPException, ValueError, KeyError) as exc:
        sys.exit(f"Diagnostics incomplete. {exc}")
    except (EOFError, KeyboardInterrupt):
        sys.exit("Exiting.")
