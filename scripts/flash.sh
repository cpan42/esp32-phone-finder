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
    echo 'Specify the serial port, e.g. bash scripts/flash.sh /dev/cu.usbserial-XXXX'
    exit 1
fi
if [[ "$mode" == check ]]; then
    echo "Resetting the hub and reading its flash ID at 115200 baud. No firmware will be written."
    exec "$pio_cmd" pkg exec -p 'platformio/tool-esptoolpy@~1.40501.0' -- \
        esptool.py --chip esp32 --port "$port" --baud 115200 flash_id
fi
if [[ "$mode" == wifi || "$mode" == wifi-only ]]; then
    py="$(dirname "$(command -v "$pio_cmd")")/python"
    [[ -x "$py" ]] || py=python3
    "$py" -c 'import serial' || { echo 'USB setup requires Python with pyserial installed.'; exit 1; }
    if [[ "$mode" == wifi-only ]]; then
        exec "$py" scripts/wifi.py "$port"
    fi
fi
echo "This will overwrite the firmware on the board at $port."
read -r -p 'Confirm the board is an ATOM Lite and enter y to continue > ' answer
[[ "$answer" == y ]] || exit 0
"$pio_cmd" run -t upload --upload-port "$port"
if [[ "$mode" == wifi ]]; then
    exec "$py" scripts/wifi.py "$port"
fi
echo 'Note the device password. Press the side reset button if the boot log is missing. Press Ctrl+C to exit.'
"$pio_cmd" device monitor -p "$port" -b 115200
