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
    raise TimeoutError("主机没有返回结果。请检查串口，并确认已烧录支持 USB 配网的固件。")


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
    print("正在等待 ESP32 启动，并检查已保存的 Wi-Fi…", flush=True)
    time.sleep(3)
    state = None
    for _ in range(4):
        state = exchange(port, "setup")
        if state:
            break
    if not state:
        raise TimeoutError("未收到配网响应。请确认固件已更新，并关闭其他串口监视器。")
    # Older firmware starts scanning immediately after disconnecting from a saved
    # network. Retry that specific failure without requiring another upload.
    state = wait_state(port, state)
    if (state.get("phase") == "ready" and not state.get("networks")
            and state.get("error") and not state.get("scanAttempts")):
        print("首次扫描未完成，稍后自动重试…", flush=True)
        time.sleep(1.5)
        state = exchange(port, "scan")
    remembered = []
    while True:
        state = wait_state(port, state)
        if state.get("phase") == "connected" and state.get("address"):
            print("已连接", printable(state["target"]))
            print("管理页  http://" + state["address"] + "/")
            print("用户名 admin，使用原设备密码。请保持主机供电。")
            return
        for field in ("problem", "error"):
            if state.get(field):
                print(state[field])
        networks = state.get("networks", []) or remembered
        if remembered and networks is remembered:
            print("\nMac 记住的网络（不代表主机能收到，请选支持 2.4 GHz 的网络）")
        else:
            print("\nESP32 附近的 2.4 GHz 网络")
        for idx, item in enumerate(networks, 1):
            signal = f"  {item['rssi']} dBm" if "rssi" in item else ""
            print(f"{idx:2}. {printable(item['ssid'])}{signal}")
        if not networks:
            print("没有可选网络。可输入 h 手动填写 2.4 GHz 网络名称。")
            if sys.platform == "darwin":
                print("也可输入 m 从这台 Mac 记住的 Wi-Fi 名称中选择。")
        choice = input("输入网络编号，r 重新扫描，h 手动输入，q 退出 > ").strip().lower()
        if choice == "q":
            return
        if choice == "r":
            remembered = []
            state = exchange(port, "scan")
            continue
        if choice == "m" and sys.platform == "darwin" and not networks:
            remembered = mac_networks()
            if not remembered:
                print("无法读取 Mac 的已存网络名称，请使用 h。")
            continue
        if choice == "h":
            name = input("网络名称 > ")
            opened = False
        elif choice.isdecimal() and 1 <= int(choice) <= len(networks):
            item = networks[int(choice) - 1]
            name, opened = item["ssid"], item["open"]
        else:
            print("请选择列表中的编号。")
            continue
        password = "" if opened else getpass("Wi-Fi 密码（输入不显示，开放网络可留空）> ")
        print("正在连接，等待路由器分配 IP…", flush=True)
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
        sys.exit(f"配网未完成。请先关闭串口监视器。{exc}")
    except (EOFError, KeyboardInterrupt):
        sys.exit("已退出配网。")
