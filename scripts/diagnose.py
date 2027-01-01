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
            raise ValueError("主机可达，但登录失败。请输入 ATOM Lite 的设备密码，而非家庭 Wi-Fi 密码。")
        data = response.read(16384)
        if response.status != 200:
            raise ValueError(f"主机返回 HTTP {response.status}，请检查是否正在配对或推送。")
        return json.loads(data) if fields is None else None
    finally:
        client.close()


def result(phone):
    if phone["pending"]:
        return "推送中"
    code = phone["result"]
    if not code:
        return "本次开机后没有推送记录"
    text = {200: "Bark 已受理", -1: "网络或 TLS 失败", -2: "Bark 响应异常",
            -3: "Wi-Fi 已断开", -4: "队列满"}.get(code, f"HTTP {code}")
    return f"{text}（{phone['age']} 秒前）"


def show(state):
    rf = state["rf"]
    print("运行", state["uptime"], "秒，Wi-Fi", state["rssi"], "dBm，最近无线信号",
          "未收到" if rf < 0 else f"{rf} 秒前")
    for p in state["phones"]:
        print("  手机", p["id"] + 1, "已配对" if p["paired"] else "未配对", result(p))


def diagnose(host):
    password = getpass.getpass("请输入设备 admin 密码（输入不显示）> ")
    auth = "Basic " + base64.b64encode(("admin:" + password).encode()).decode()
    del password
    before = request(host, auth)
    show(before)
    if before["setup"]:
        return print("主机处于配网模式。检查盒盖是否压住正面按钮。")
    if before["learning"] >= 0:
        return print("主机正在配对，期间会暂停呼叫。等 30 秒后重试。")
    paired = [p for p in before["phones"] if p["paired"]]
    if not paired:
        return print("没有已绑定的手机，请先到管理页检查配对状态。")
    input("先松开按钮 3 秒，靠近主机短按一次已配对的按钮，然后按回车。")
    for delay in (1, 5):
        time.sleep(delay)
        after = request(host, auth)
        show(after)
    if after["uptime"] < before["uptime"]:
        return print("本次检测期间主机发生重启。请检查供电、复位键和盒盖。")
    if len(paired) != 1:
        return
    target = paired[0]["id"]
    if input("若仍没响，可单独测试手机 %d 的最大音量推送。输入 y 发送一次，回车跳过 > " %
             (target + 1)).strip().lower() != "y":
        return
    if after["revision"] != before["revision"]:
        return print("设备配置有变化，已取消推送。")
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
            sys.exit("请使用主机的局域网 IPv4 地址。")
        diagnose(host)
    except (OSError, http.client.HTTPException, ValueError, KeyError) as exc:
        sys.exit(f"检查未完成：{exc}")
    except (EOFError, KeyboardInterrupt):
        sys.exit("已退出。")
