#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -z "${PLATFORMIO_CORE_DIR:-}" && -d .pio/core/packages ]]; then
    export PLATFORMIO_CORE_DIR="$PWD/.pio/core"
fi
if command -v pio >/dev/null; then
    pio_cmd=pio
else
    pio_cmd=.venv/bin/pio
    if [[ ! -x "$pio_cmd" ]]; then
        python_bin="${PYTHON:-python3}"
        if [[ -z "${PYTHON:-}" && "$(uname)" == Darwin && -x /usr/bin/python3 ]]; then
            python_bin=/usr/bin/python3
        fi
        "$python_bin" -m venv .venv
        .venv/bin/python -m pip install --upgrade pip platformio
    fi
fi
mode=upload
case "${1:-}" in
    --check|--wifi-only|--wifi|--build-only) mode="${1#--}"; shift ;;
esac
if [[ "$mode" != check && "$mode" != wifi-only ]]; then
    "$pio_cmd" run
    if [[ "$mode" == build-only ]]; then exit 0; fi
fi
port="${1:-}"
if [[ -z "$port" && "$(uname)" == Darwin ]]; then
    shopt -s nullglob
    ports=(/dev/cu.usbserial-* /dev/cu.wchusbserial* /dev/cu.usbmodem*)
    if (( ${#ports[@]} == 1 )); then port="${ports[0]}"; fi
fi
if [[ -z "$port" || ! -c "$port" ]]; then
    "$pio_cmd" device list
    echo '请指定主机串口，例如 bash scripts/flash.sh /dev/cu.usbserial-XXXX'
    exit 1
fi
if [[ "$mode" == check ]]; then
    echo "复位主机并读取闪存 ID（115200 波特，不写入固件）"
    exec "$pio_cmd" pkg exec -p 'platformio/tool-esptoolpy@~1.40501.0' -- \
        esptool.py --chip esp32 --port "$port" --baud 115200 flash_id
fi
if [[ "$mode" == wifi || "$mode" == wifi-only ]]; then
    py="$(dirname "$(command -v "$pio_cmd")")/python"
    [[ -x "$py" ]] || py=python3
    "$py" -c 'import serial' || { echo 'USB 配网需要安装 pyserial 的 Python 环境'; exit 1; }
    if [[ "$mode" == wifi-only ]]; then
        exec "$py" scripts/wifi.py "$port"
    fi
fi
echo "即将通过 $port 覆盖开发板当前固件。"
read -r -p '确认设备为 ATOM Lite 后输入 y 继续：' answer
[[ "$answer" == y ]] || exit 0
"$pio_cmd" run -t upload --upload-port "$port"
if [[ "$mode" == wifi ]]; then
    exec "$py" scripts/wifi.py "$port"
fi
echo '请记下设备密码。若未看到启动信息，请按一下侧面复位键。按 Ctrl+C 退出串口。'
"$pio_cmd" device monitor -p "$port" -b 115200
