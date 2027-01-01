<p align="center">
  <img src="assets/icon.svg" width="112" height="112" alt="Phone Finder">
</p>

<h1 align="center">ESP32 Phone Finder</h1>
<p align="center"><a href="README.md">简体中文</a> · <strong>English</strong></p>

Put a wireless button on the fridge. When you lose your iPhone, press it once to send a Critical Alert through Bark. The button runs on a coin cell. Only the ESP32 hub needs continuous power and Wi-Fi. Once paired, it works with your computer off and the dashboard closed.

<p align="center">
  <img src="assets/hardware.jpg" width="420" alt="A 433 MHz wireless button above an ATOM Lite connected by a Grove cable to the RF433R receiver on the right">
</p>

```text
Button ──433.92 MHz──▶ RF433R ──GPIO 32──▶ ATOM Lite
                                               │
                                        Wi-Fi / HTTPS
                                               ▼
                                       Bark → APNs → iPhone
```

**Tested at home** · One button paired with one iPhone. Ringing worked after a power cycle, on a power bank and on USB power from a wall outlet. The phone typically rang in 1–2 seconds, with one delay of about 4 seconds. Check range and latency at your intended installation site.

**Still to verify** · Two phones with separate buttons, recovery after a router restart, long-term operation and the revised Wi-Fi scanner on real hardware. When an earlier scan failed, choosing a saved network on macOS worked.

[Flash and connect](#flash-and-connect) · [Pair and use](#pair-and-use) · [Troubleshooting](#troubleshooting) · [Roadmap in Chinese](ROADMAP.md)

**Language** · Use the button at the top right of the setup page or dashboard to switch between English and Simplified Chinese. English browsers start in English. Other browsers start in Chinese. The browser saves your choice separately for each address. Terminal prompts are in English. The Bark notification stays in Chinese (“Find my phone” / “I’m here”).

**Upgrading an existing hub** · Connect over USB, run `bash scripts/flash.sh` and refresh the dashboard. The page ships with the firmware. A normal upload preserves Wi-Fi settings, phones and button pairings.

## Hardware

| Part | Quantity | Purpose |
| --- | --- | --- |
| [M5Stack ATOM Lite](https://docs.m5stack.com/en/core/Atom-Lite) | 1 | ESP32 hub with USB-C power and 2.4 GHz Wi-Fi |
| [M5Stack Unit RF433R](https://docs.m5stack.com/en/unit/rf433_r) | 1 | SYN531R receiver, connected with the supplied Grove cable |
| 433.92 MHz wireless button | 1 per phone | 1527 learning code, decoded as rc-switch protocol 1, 24 bits. Each button needs a distinct code. |
| USB-C data cable | 1 | Flashing, power and serial diagnostics |

On the supplied cable, white carries receiver data to GPIO 32, yellow is unused, red is 5 V and black is ground. The onboard RGB LED uses GPIO 27 and the front button uses GPIO 39.

Test before mounting the button. In one home, a previously unreachable room worked after moving the RF433R away from the hub and unfolding the cable. Several things changed at once, so the exact cause is unknown.

## Flash and connect

You can set up Wi-Fi with just the ATOM Lite, a data cable and a computer. Connect the receiver and add phones later. Run these commands from the project root on macOS or Linux. The first build requires Python 3, Bash and internet access. The script uses an existing PlatformIO installation or installs it in a project-local virtual environment.

| Task | Command |
| --- | --- |
| Flash and configure Wi-Fi over USB | `bash scripts/flash.sh --wifi` |
| Start the USB Wi-Fi wizard only | `bash scripts/flash.sh --wifi-only` |
| Flash and open the serial monitor for phone setup | `bash scripts/flash.sh` |
| Reset and read the flash ID without writing firmware | `bash scripts/flash.sh --check` |
| Build without connecting a board | `bash scripts/flash.sh --build-only` |

### Set up Wi-Fi over USB

1. Close any serial monitor with Ctrl+C. Run `bash scripts/flash.sh --wifi`. Check the model and serial port before entering `y`. Flashing overwrites the current firmware.
2. If the hub is already connected, the wizard prints its dashboard address. Otherwise, choose a network by number and enter its password. Input is hidden. Enter `r` to rescan or `h` to type the network name. Case, hyphens and underscores matter.
3. If the list is empty on macOS, enter `m` to choose a network remembered by your Mac. Some entries may be out of range or 5 GHz only. The wizard never reads passwords from Keychain.
4. Wait for an IP address. Open the printed URL from the same home network. Sign in as `admin` with the **Device password** from the serial boot log. This is separate from the home Wi-Fi password.

**First login** · If you missed the password, let the wizard exit, open a serial monitor at 115200 baud and tap the side reset button. With the project virtual environment, run `.venv/bin/python -m serial.tools.miniterm <port> 115200`. Press Ctrl+] to exit.

**Serial port** · On macOS the script selects the port automatically when exactly one matching USB port exists. To specify a port, run a command such as `bash scripts/flash.sh --wifi /dev/ttyUSB0`. The wizard uses pyserial from the PlatformIO Python environment.

**Change networks** · Hold the front button during reset and release it when the LED turns blue. Run `bash scripts/flash.sh --wifi-only` or use the hotspot method below.

### Set up Wi-Fi with a phone

1. Run `bash scripts/flash.sh` and note the device password in the serial monitor. On first boot, or when powered on with the front button held down, the hub starts a `Finder-xxxx` hotspot.
2. Join the hotspot with the device password. Stay connected even if your phone reports no internet. Open <http://192.168.4.1/> and sign in as `admin` with the same password.
3. Select a network and enter its password. The hub keeps the hotspot active while it waits up to 20 seconds for an IP address. It saves the new settings only after success. You can retry on the same page.
4. Note the IP address shown on the page. Rejoin the same home network on your phone, then tap the address. You can also try <http://phone-finder.local/>. The hotspot closes about a minute after success.

If the saved network is unavailable for 25 seconds at startup, the hub opens its setup hotspot. It periodically retries the saved network while no clients are connected to the hotspot. Changing Wi-Fi preserves phones and pairings.

## Pair and use

1. Install [Bark](https://github.com/Finb/Bark) on your iPhone and allow notifications and Critical Alerts. Choose **Add phone**, enter a name and paste just the Bark key. **Test ring** lets you check delivery first. The alert can be loud.
2. Select **Pair button** and press the wireless button within 30 seconds. The hub learns the first compatible unused code. All button calls pause during pairing. Existing bindings stay intact. Pair one button at a time.
3. Repeat for each additional phone. The hub supports up to eight phones with one button each. You can unpair, pair again or delete a phone. Settings persist in ESP32 nonvolatile storage (NVS) across power cycles.
4. Release the button and wait three seconds before pressing it again. Repeated frames from one press trigger one request. Each button has a separate cooldown. Simultaneous transmissions can collide.

The hub sends an HTTPS request to Bark. It percent-encodes the UTF-8 path shown here in readable form.

```text
GET https://api.day.app/{key}/找手机/我在这里?level=critical&volume=10&call=1
```

Both the hub and iPhone need internet access. **Accepted by Bark** means both the HTTP status and the response body's `code` were 200. Failed or timed-out requests are never retried automatically, and offline presses are discarded. The dashboard shows Wi-Fi, IP address, uptime, the last decoded RF signal and the latest request per phone since startup. It cannot verify phone connectivity, actual ringing or button battery level.

| LED | Meaning |
| --- | --- |
| Solid blue / rapidly blinking blue | Wi-Fi setup / waiting for a button |
| Blinking orange / dim green | Connecting to Wi-Fi / connected |
| Brief green / brief red | Pairing or request succeeded / failed |

If pairing times out, press the button near the receiver and check the protocol and bit count in the serial log. Record both values if the signal format differs. The receiver cannot distinguish two buttons that send identical codes.

## Troubleshooting

Run diagnostics from a computer on the same trusted network. If the local hostname fails to resolve, append the hub’s LAN IP from the serial log.

```sh
python3 scripts/diagnose.py
```

Enter the device password and follow the prompt to press the physical button. The script compares uptime, recent RF activity and phone request results before and after the press. With exactly one paired phone, it offers a single full-volume test. Enter `y` to send it or press Enter to skip.

| Symptom | What to check |
| --- | --- |
| Upload loses contact after switching baud rates | Close other serial applications and run `--check`. The project uses the tested 115200 baud rate. |
| Dashboard unreachable | Verify the IP and try another device on the same network. If uptime is short, check power and whether the case presses a button. |
| Works only at close range | Check **Last RF signal**. Move the receiver away from obstructions and test at the intended location. |
| RF activity but no new request | Check the pairing, exit pairing mode and wait three seconds after releasing the button. |
| Bark accepted the request but the phone stayed silent | Check the target phone and Bark’s notification and Critical Alert permissions. Try **Test ring** to isolate the push path. |

## Privacy and deployment

- The local dashboard uses HTTP Basic authentication over unencrypted HTTP. Use a trusted private network and keep the dashboard off the public internet. The device prints its password over USB at startup. NVS is unencrypted by default. Erase flash before transferring ownership.
- The state API omits Bark keys. Keep real keys, Wi-Fi passwords and serial logs containing device credentials private. Bark requests use the ESP-IDF CA bundle with redirects disabled.
- The 433 MHz buttons transmit one-way fixed codes. Pairing learns a code without mutual authentication. Keep other transmitters quiet during pairing. Avoid using this mechanism for access control or safety alarms.

## Development

```sh
c++ -std=c++11 -Wall -Wextra -Werror -Iinclude tests/receiver.cpp -o /tmp/finder-test
/tmp/finder-test
node tests/ui.cjs
python3 -B tests/usb_wifi.py
python3 -B tests/diagnose.py
bash scripts/flash.sh --build-only
```

Use a C++11 compiler, Node.js 22 and Python 3 for the tests. PlatformIO builds the `m5stack-atom` firmware. The Arduino loop owns configuration and runtime state. A separate task sends Bark requests one at a time.

The dashboard lives in `web/index.html`. Keep the English text in the page and firmware in sync with the keys in `web/zh.json`. At build time, `scripts/embed.py` embeds the page, translations and `assets/icon.svg` in firmware. No separate filesystem upload is needed.

## License

Project code is licensed under [MIT](LICENSE). Third-party dependencies retain their own licenses.
