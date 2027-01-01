"""Configure the ATOM Lite over the local USB serial link, without switching Wi-Fi."""
import json
import subprocess
import sys
import time
from getpass import getpass


def exchange(port, op, **data):
    payload = json.dumps(dict(op=op, **data), ensure_ascii=False).encode("utf-8")
    port.write(b"FINDER " + payload + b"\n")
    deadline = time.monotonic() + 2
    while time.monotonic() < deadline:
        line = port.readline()
        if not line.startswith(b"FINDER "):
            continue  # Never echo boot logs, which can include device credentials.
        try:
            return json.loads(line[7:])
        except (ValueError, UnicodeError):
            continue
    return None


def wait_state(port, initial=None, timeout=32):
    state = initial
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if state and state.get("phase") not in ("scanning", "joining"):
            return state
        time.sleep(0.6)
        state = exchange(port, "status")
    raise TimeoutError("No reply. Check the serial port and confirm the firmware supports USB setup.")


def printable(value):
    return "".join(c if c.isprintable() else "?" for c in value)


def mac_networks():
    """Only read remembered network names, never password data."""
    def networksetup(*args):
        return subprocess.check_output(
            ["/usr/sbin/networksetup", *args], text=True, timeout=6,
            stderr=subprocess.DEVNULL,
        ).splitlines()

    try:
        ports = networksetup("-listallhardwareports")
        for i, line in enumerate(ports[:-1]):
            if line.endswith((": Wi-Fi", ": AirPort")):
                device = ports[i + 1].partition(": ")[2]
                names = networksetup("-listpreferredwirelessnetworks", device)
                return [{"ssid": line[1:], "open": False} for line in names
                        if line.startswith("\t") and len(line) > 1]
    except (OSError, subprocess.SubprocessError, UnicodeError):
        pass
    return []


def configure(port):
    print("Waiting for the ESP32 to start and check its saved network…", flush=True)
    time.sleep(3)
    state = None
    for _ in range(4):
        state = exchange(port, "setup")
        if state:
            break
    if not state:
        raise TimeoutError("No setup response. Check the firmware version and close other serial monitors.")
    # Older firmware starts scanning immediately after disconnecting from a saved
    # network. Retry that specific failure without requiring another upload.
    state = wait_state(port, state)
    if (state.get("phase") == "ready" and not state.get("networks")
            and state.get("error") and not state.get("scanAttempts")):
        print("First scan failed. Retrying shortly…", flush=True)
        time.sleep(1.5)
        state = exchange(port, "scan")
    remembered = []
    while True:
        state = wait_state(port, state)
        if state.get("phase") == "connected" and state.get("address"):
            print("Connected to", printable(state["target"]))
            print("Dashboard  http://" + state["address"] + "/")
            print("Sign in as admin with the device password. Keep the hub powered.")
            return
        for field in ("problem", "error"):
            if state.get(field):
                print(state[field])
        if state.get("scanDetail"):
            print(state["scanDetail"])
        networks = state.get("networks", []) or remembered
        if remembered and networks is remembered:
            print("\nSaved networks on this Mac. Choose a nearby network that supports 2.4 GHz.")
        else:
            print("\nNearby 2.4 GHz networks detected by the ESP32")
        for idx, item in enumerate(networks, 1):
            signal = f"  {item['rssi']} dBm" if "rssi" in item else ""
            print(f"{idx:2}. {printable(item['ssid'])}{signal}")
        if not networks:
            print("No networks found. Enter h to type a 2.4 GHz network name.")
            if sys.platform == "darwin":
                print("Enter m to choose from networks saved on this Mac.")
        choice = input("Network number, r to rescan, h for manual entry, q to quit > ").strip().lower()
        if choice == "q":
            return
        if choice == "r":
            remembered = []
            state = exchange(port, "scan")
            continue
        if choice == "m" and sys.platform == "darwin" and not networks:
            remembered = mac_networks()
            if not remembered:
                print("Could not read saved networks on this Mac. Use h for manual entry.")
            continue
        if choice == "h":
            name = input("Network name > ")
            opened = False
        elif choice.isdecimal() and 1 <= int(choice) <= len(networks):
            item = networks[int(choice) - 1]
            name, opened = item["ssid"], item["open"]
        else:
            print("Choose a number from the list.")
            continue
        password = "" if opened else getpass("Wi-Fi password (hidden, leave blank for an open network) > ")
        print("Connecting and waiting for an IP address…", flush=True)
        state = exchange(port, "wifi", ssid=name, **{"pass": password})
        del password


if __name__ == "__main__":
    import serial

    try:
        with serial.Serial(port=None, baudrate=115200, timeout=0.5, write_timeout=2) as usb:
            usb.dtr = usb.rts = False
            usb.port = sys.argv[1]
            if not usb.is_open:
                usb.open()
            configure(usb)
    except (OSError, TimeoutError, serial.SerialException) as exc:
        sys.exit(f"Setup incomplete. Close any other serial monitor. {exc}")
    except (EOFError, KeyboardInterrupt):
        sys.exit("Setup canceled.")
