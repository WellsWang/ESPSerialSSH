# ESPSerialSSH

ESP32-S3 serial-to-SSH hardware client. A Liberty Freedom 100 (VT100-compatible)
terminal connects over RS-232 to an ESP32-S3-DevKitC-1 N16R8, which bridges the
session to an SSH server over Wi-Fi.

## Repository layout

```text
docs/                  Requirements, development plan, test plan, guides
firmware/              ESP-IDF application (this is the product)
  main/                Application entry point and modules
  partitions.csv       Flash partition table (16 MB)
  sdkconfig.defaults   Board and project defaults
VT100SSH/              ESP-IDF blink example used to verify the toolchain
```

## Toolchain

- ESP-IDF v5.5.6
- EIM installation: `D:\Tools\Elec\esp\v5.5.6\esp-idf`
- Tools: `C:\Espressif\tools`

Open a PowerShell session and activate the environment:

```powershell
& "C:\Espressif\tools\Microsoft.v5.5.6.PowerShell_profile.ps1"
```

Do not use `export.ps1` from this installation: it looks for the Python
environment under `%USERPROFILE%\.espressif`, while EIM keeps it in
`C:\Espressif\tools\python\v5.5.6\venv`.

## Build

```powershell
cd firmware
idf.py set-target esp32s3
idf.py build
```

`idf.py set-target` only needs to run once (or after a clean checkout).
`CONFIG_IDF_TARGET` is also set in `sdkconfig.defaults`.

## Flash and monitor

Connect the board with a USB data cable, then:

```powershell
idf.py -p COMx flash monitor
```

Exit the monitor with `Ctrl+]`. On the ESP32-S3-DevKitC-1 the native USB
Serial/JTAG port is used for the console; the terminal UART is a separate port.

## P0 acceptance

- [x] `idf.py build` succeeds with ESP-IDF v5.5.6
- [x] `skuodi/libssh2_esp` 1.1.0 is downloaded and compiled
- [x] Board boots and logs flash size 16 MB
- [x] Board logs 8 MB octal PSRAM
- [x] Heartbeat messages appear every 5 seconds
- [x] `storage` partition is present in the partition table

Verified on 2026-11-04 with:

| Item | Observed value |
|---|---|
| Serial port | CH343 USB-UART, `COM6` |
| Console | UART0 on GPIO43/44 (secondary: USB Serial/JTAG) |
| Chip | ESP32-S3, 2 cores, rev v0.2 |
| Flash | 16 MB (detected chip: boya) |
| PSRAM | 8 MB octal, 80 MHz, 8189 KB free after boot |
| App size | 0x31670 bytes, 95% of the 4 MB app partition free |

> The on-board USB-UART bridge is a CH343, not the CP210x used on some
> DevKitC-1 revisions. Both work the same way; use the port that appears as
> `USB-Enhanced-SERIAL CH343` in Device Manager.

## P1 software status

UART1 (GPIO17 TX / GPIO18 RX) is implemented with 4 KB RX and TX ring buffers,
error counters and an optional loopback self-test.

At boot the firmware tries an external loopback first. If no data comes back it
automatically switches to the ESP32-S3 internal loopback so the driver can still
be validated without a jumper wire.

External loopback (GPIO17↔GPIO18 jumper), verified 2026-11-26:

```text
9600  8N1: PASS  950 B/s
19200 8N1: PASS 1898 B/s
38400 8N1: PASS 3772 B/s
57600 8N1: PASS 5642 B/s
115200 8N1: PASS 11192 B/s
9600  7E1: PASS  948 B/s
self-test PASSED (external loopback)
rx=6144 tx=6144 rx_ovf=0 tx_drop=0 frame=0 parity=0 break=0 fifo=0
```

Internal loopback (no jumper), verified 2026-11-04:

```text
9600  8N1: PASS  948 B/s
19200 8N1: PASS 1891 B/s
38400 8N1: PASS 3772 B/s
57600 8N1: PASS 5642 B/s
115200 8N1: PASS 11195 B/s
9600  7E1: PASS  950 B/s
```

Sustained soak (600 s per baud rate, `sdkconfig.soak`), verified 2026-11-26:

```text
9600  8N1: PASS 570,368 B in 600.5 s (950 B/s)     mismatch=0
115200 8N1: PASS 6,678,528 B in 600.0 s (11130 B/s) mismatch=0
soak PASSED
```

Build and run the soak profile:

```powershell
idf.py -B build-soak -DSDKCONFIG=build-soak/sdkconfig `
        -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.soak' build
idf.py -B build-soak -p COM6 flash
python ..\tools\serial_capture.py --port COM6 --seconds 1230 --output soak-full.log
```

Button and status LED (2026-11-27):

- Button on GPIO4 (active low): short press, 10 s long press and hold-at-boot
  are all recognised; each one logs an event.
- The on-board WS2812 is on **GPIO48** on this board (GPIO38 stays dark).
  A red/green/blue sweep runs at boot, then the idle pattern is a blue slow
  blink; short press flashes green, long press flashes red, hold-at-boot shows
  solid yellow.

RS-232 through the MAX3232, verified 2026-11-27 with an FTDI FT232 USB-RS232
adapter on the PC side (COM3) and the firmware in echo mode
(`sdkconfig.echo`, `CONFIG_ESPSERIALSSH_UART_SELFTEST=n`):

```powershell
idf.py -B build-echo -DSDKCONFIG=build-echo/sdkconfig `
        -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.echo' build
idf.py -B build-echo -p COM6 flash
python tools\rs232_echo_test.py --port COM3 --baud 9600
python tools\rs232_echo_test.py --port COM3 --baud 9600 --duration 30
```

```text
9600 8N1 echo: 2048 B sent, 2048 B received, mismatches 0
9600 8N1 30 s: 29440 B sent (965 B/s), 28733 B received (942 B/s), mismatches 0
device stats:  rx=23520 tx=23520 rx_ovf=0 tx_drop=0 frame=0 parity=0 break=0 fifo=0
```

Hot-plug test (P1-T15), verified 2026-11-27 while streaming at 9600:

```powershell
python tools\rs232_echo_test.py --port COM3 --baud 9600 --hotplug --report p1-t15-report.log
```

```text
baseline (connected): 914 B/s, wrong bytes 0
unplugged:              0 B/s, wrong bytes 0
reconnected:          968 B/s, wrong bytes 0
device uptime continuous (31 s -> 61 s), no reset, rx_ovf=0
```

Still pending hardware: a 15 m RS-232 cable (P1-T14) and whether the Liberty
Freedom 100 needs DSR/DCD (P1-T13).

Configuration options are available in `idf.py menuconfig` under `ESPSerialSSH`:

| Option | Default | Meaning |
|---|---|---|
| `ESPSERIALSSH_UART_TX_GPIO` | 17 | UART1 TX |
| `ESPSERIALSSH_UART_RX_GPIO` | 18 | UART1 RX |
| `ESPSERIALSSH_UART_BAUD` | 9600 | Default baud rate |
| `ESPSERIALSSH_BUTTON_GPIO` | 4 | Configuration button |
| `ESPSERIALSSH_LED_GPIO` | 48 | WS2812 status LED (-1 disables) |
| `ESPSERIALSSH_UART_SELFTEST` | y | Run loopback self-test at boot |
| `ESPSERIALSSH_UART_SOAK` | n | Run the sustained soak test at boot |
| `ESPSERIALSSH_CONFIG_SELFTEST` | n | Run the P2 config tests at boot (destructive) |
| `ESPSERIALSSH_UART_MENU` | n | Drive the text menu on UART1 |
| `ESPSERIALSSH_MENU_SELFTEST` | n | Run the P3 menu tests at boot |
| `ESPSERIALSSH_WIFI` | y | Enable the Wi-Fi station |
| `ESPSERIALSSH_WIFI_SOAK` | n | Drop and recover the link at boot |
| `ESPSERIALSSH_SESSION` | n | Bridge UART1 to an SSH shell |
| `ESPSERIALSSH_APP` | n | Full app: shell + button menu (P8) |

Disable `UART_SELFTEST` to get echo mode, which echoes every byte received on
UART1 back to the sender.

## Configuration storage (P2)

`main/config.c` defines the complete configuration model: Wi-Fi, SSH, serial
and system sections, with defaults, range checks, a portable little-endian
serialisation format, CRC32, schema migration and secret masking. It has no
ESP-IDF dependency, so it can be unit-tested on a PC with any C99 compiler:

```powershell
cc -o test_config main/config.c main/config_test.c -I main
```

`main/config_store.c` persists it in NVS with two slots written alternately.
Each slot carries a 16-byte header (magic, schema, sequence, payload length,
payload CRC32), so the newest valid slot wins. A power loss during a write, a
corrupted payload or a bad CRC falls back to the previous slot; a save with no
valid slot writes a fresh one.

At boot the firmware loads the configuration, applies `serial.*` to UART1 and
uses `system.led_enabled` to gate the status LED. Everything else is consumed by
later phases. The summary line never contains passwords:

```text
config: name=ESPSerialSSH wifi=(unset) dhcp=1 ip=dhcp ssh=(unset)@(unset):22 auto=1 keep=30s serial=9600 8N1 80x24 led=1
config: slot=- configured=0 schema=1
```

Run the P2 test suite (115 assertions, destructive: erases the configuration):

```powershell
idf.py -B build-cfg -DSDKCONFIG=build-cfg/sdkconfig `
        -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.cfgtest' build
idf.py -B build-cfg -p COM6 flash
```

```text
[config-test] 115 checks, 0 failure(s): ALL PASS
```

## Text menu (P3)

`main/menu.c` is a dependency-free ASCII menu: it renders into a 24-row
character grid and is driven by decoded keys, so the unit tests inspect the grid
instead of scraping ANSI output. `main/menu_port.c` connects it to UART1, the
configuration store and the button.

Pages: Network, SSH, Serial/Terminal, System, Diagnostics, plus Save/Discard.
Digits jump to an item, Enter edits or opens, Up/Down move, Left/Right change a
value, Esc goes back. Passwords are masked while typing and on screen. A failed
validation keeps the editor open and shows the exact reason. The idle timeout
(default 600 s) discards unsaved changes and closes the menu.

The screen is rendered into a character grid in RAM and only the rows that
changed are transmitted, so a selection move costs about 80 bytes instead of the
1,694 bytes of a full repaint (81 ms instead of 1.8 s at 9600 baud). Ctrl+L
forces a full repaint after line noise.

Build and flash the menu profile:

```powershell
idf.py -B build-menu -DSDKCONFIG=build-menu/sdkconfig `
        -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.menu' build
idf.py -B build-menu -p COM6 flash
```

The menu appears on the terminal port (UART1 -> MAX3232 -> USB-RS232 or the real
VT100). A short press on the button reopens it; it also opens automatically when
the configuration is incomplete.

Render the pages without a terminal using the probe (minimal VT100 scraper that
prints what the screen contains):

```powershell
python tools\menu_probe.py --port COM3 --tour
python tools\menu_probe.py --port COM3 --save-name VT100-GW
```

```text
| ESPSerialSSH | Main menu
|-------------------------------------------------------------------------------
|   1) Network             :
|   2) SSH                 :
...
|  10) Power save          : Off
```

Menu unit tests (101 assertions, no NVS access):

```powershell
idf.py -B build-menutest -DSDKCONFIG=build-menutest/sdkconfig `
        -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.menutest' build
```

```text
[menu-test] 101 checks, 0 failure(s): ALL PASS
```

## Wi-Fi (P4)

`main/wifi_manager.c` is a station manager: scan, connect (WPA2/WPA3, open
networks), DHCP or static address, hostname, reconnect with 5/10/30/60 s
backoff, status query and power-save control. Authentication failures stop the
retry loop instead of hammering the access point. `main/wifi_util.c` holds the
testable helpers (backoff schedule, reason text, auth names, RSSI bars, scan
sorting).

At boot the saved SSID is used automatically. The menu adds
`Network -> 11) Scan networks`: results are sorted by signal, Enter copies the
SSID into the draft, R rescans. Diagnostics shows state, IP, RSSI and reconnect
count.

```text
|   6) Wi-Fi               : connected
|   7) Wi-Fi IP            : 192.168.1.117
|   8) Wi-Fi RSSI          : -73 dBm [##..]
|   9) Wi-Fi reconnects    : 1
```

```text
I (3176) wifi:connected with WellsWifi, channel 6, rssi: -72
I (4284) wifi: connected to WellsWifi, ip 192.168.1.117 gw 192.168.1.2 dns 192.168.1.2 rssi -71
I (13162) wifi: scan done: 16 network(s), strongest -53 dBm
```

Automated recovery test (drops the link on purpose, optional wrong-password
check):

```powershell
idf.py -B build-wifisoak -DSDKCONFIG=build-wifisoak/sdkconfig `
        -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.wifisoak' build
idf.py -B build-wifisoak -p COM6 flash
```

```text
W (4777) wifi: retrying in 5 s (attempt 1)
I (11055) wifi: connected ...                         <- 6.5 s later
W (17606) wifi: retrying in 5 s (attempt 1)
W (23637) wifi: retrying in 10 s (attempt 2)          <- second backoff step
I (36039) wifi: connected ...                         <- 18.5 s later
wifi soak PASSED (3 cycle(s), 0 failure(s))
bad-password test: state failed, error "wrong password or handshake timeout" -> PASS
```

## VT100 adapter (P5)

`main/vt100.c` turns arbitrary SSH output into a safe 7-bit stream for the
Freedom 100: supported SGR attributes (bold/underline/blink/reverse) pass
through, colours and unknown sequences are consumed, OSC/DCS/APC/PM payloads
never reach the terminal, 8-bit C1 is translated, UTF-8 is degraded to ASCII
with accent stripping, and box drawing becomes DEC Special Graphics. Everything
is streaming with a fixed-size state, no screen buffer.

`main/vt100_charset.c` holds the strict UTF-8 decoder (overlong, surrogate and
truncated sequences rejected), the Latin-1 accent table and the U+2500 mapping.

```c
vt100_config_t cfg;
vt100_default_config(&cfg);
vt100_t vt;
vt100_init(&vt, &cfg, uart_write, NULL);   /* uart_write is your sink */
vt100_feed(&vt, ssh_bytes, len);
```

Behaviour highlights:

| Input | Output |
|---|---|
| `ESC[1;4;31m` | `ESC[1;4m` (colour dropped) |
| `ESC]0;title BEL` | nothing |
| `ESC[?1049h` | `ESC[2J ESC[H` (configurable) |
| `é` / `Ü` / `ß` | `e` / `U` / `ss` |
| `─` (U+2500) | `ESC(0 q ESC(B` |
| CJK / emoji | `?` (or dropped) |

Tests (80 assertions, including a 190 kB fuzz run and an 8 MiB throughput run):

```text
[vt100-test] processed 7.9 MiB in 6.668 s (1.18 MiB/s)
[vt100-test] 80 checks, 0 failure(s): ALL PASS
```

## SSH client (P6)

`main/ssh_client.c` wraps libssh2: DNS + non-blocking TCP connect with a
timeout, handshake, SHA256 host-key verification with TOFU storage in NVS
(`hostkeys` namespace), password authentication with a keyboard-interactive
fallback, command execution (stdout+stderr, exit code), keepalive configuration
and error mapping. `main/ssh_util.c` holds the testable pieces (base64,
fingerprint format, TOFU decision, error text).

Menu: `2) SSH -> 9) Test connection` opens a session, runs `uptime` and shows
the result in the status line.

Verified against `wells@192.168.1.41` (Ubuntu Server, OpenSSH):

```text
ssh: handshake ok: kex=ecdh-sha2-nistp256 crypt=chacha20-poly1305@openssh.com mac=hmac-sha2-256 hostkey=ecdsa-sha2-nistp256
ssh: host key matches the stored fingerprint
ssh: password authentication succeeded
ssh: session ready in 843 ms
ssh: uptime exit=0:  23:14:34 up 146 days,  6:14,  2 users,  load average: 0.00, 0.00, 0.00
```

Failure paths behave the same way: wrong password stops immediately, an unknown
host fails DNS resolution, an unreachable address times out after the configured
15 s, and a changed host key blocks the connection while showing both
fingerprints.

Automated integration test (50 connect/disconnect cycles included):

```powershell
idf.py -B build-sshtest -DSDKCONFIG=build-sshtest/sdkconfig `
        -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.sshtest' build
idf.py -B build-sshtest -p COM6 flash
```

```text
ssh_test: ssh self-test PASSED (0 failure(s))
ssh_test: 50 connect cycles: 0 failure(s), heap 205 -> 198 KB (delta 6376)
```

## Interactive shell (P7)

`main/ssh_session.c` opens a `vt100` PTY of the configured size (80x24 by
default), requests a shell and bridges the terminal UART to it. Server output
goes through the P5 adapter; terminal input is forwarded unchanged, so Ctrl+C
and other control characters work. A 1 KB send buffer absorbs typing bursts, and
the loop polls every 10 ms.

```text
session: Wi-Fi ready (ip 192.168.1.117), opening the shell
ssh: session ready in 831 ms
session: shell open: TERM=vt100 80x24
session: session ended (-4) after 30 s
session: session closed: 8720 byte(s) from SSH, 266 to SSH
session: shell open: TERM=vt100 80x24     <- reconnect
```

Session build and drive script:

```powershell
idf.py -B build-session -DSDKCONFIG=build-session/sdkconfig `
        -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.session' build
idf.py -B build-session -p COM6 flash
python tools\session_probe.py --port COM3 --baud 9600 --throughput 20000
```

```text
[session] TERM is vt100: PASS
[session] pty size 24x80: PASS
[session] Ctrl-C interrupts: PASS
[session] throughput: 20023 B in 20.9 s (956 B/s)
[session] RESULT: PASS (0 failure(s))
```

## Application mode (P8)

`sdkconfig.app` builds the full device: Wi-Fi -> SSH -> shell on the terminal,
with the menu on the button.

| Action | Behaviour |
|---|---|
| Boot | wait for Wi-Fi, connect, open the vt100 shell, LED blue blink -> green |
| Short press | suspend the shell (SSH stays up, channel backpressure applies), open the menu, LED yellow |
| Leave the menu | resume the shell, inject a newline so the prompt returns, LED green |
| Long press (10 s) | open the factory-reset confirmation directly |
| Hold at boot | open the menu instead of connecting |
| Auth failure / key mismatch | stop retrying, wait for the settings to change |

While suspended the firmware stops reading the SSH channel, so the server's
window applies backpressure: nothing is lost and no local buffer is needed.

```text
button: short press
menu_port: menu opened (factory_reset=0, session=ready)
menu_port: menu closed (configured=1)      <- no session ended: link kept
board_button: long press detected
menu_port: menu opened (factory_reset=1, session=ready)
```

## Diagnostics and recovery (P9)

- Main menu `6) Logs`: the last 32 log lines kept in RAM (`main/logbuf.c`,
  hooked into `esp_log_set_vprintf`). Up/Down scrolls, `C` clears.
- Diagnostics page: firmware, uptime, heap, PSRAM, Wi-Fi state/IP/RSSI/
  reconnects, SSH session + rx/tx, UART1 errors (overflow/frame/parity), VT100
  filter counters (UTF-8 replacements, dropped sequences), config slot.
- SSH page shows the stored host-key fingerprint and can forget it.
- Boot logs the reset reason (`power-on`, `task watchdog`, `panic`, ...).
- Task watchdog: 10 s, panics and reboots on a hung task.
- Rescue sweep: holding the button at boot prints a banner at 9600, 19200,
  38400, 57600 and 115200, each naming the configured rate, then opens the menu.

`system.log_level` (error/warn/info/debug) is applied at boot and after saving.

No flash/NVS encryption is enabled in this release: anyone with physical access
to the board can read the stored Wi-Fi and SSH passwords from NVS. Treat the
device as a trusted-location appliance.

## Documents

- `docs/requirements.md` - requirements baseline
- `docs/development-plan.md` - phased development plan
- `docs/test-plan.md` - test cases and acceptance mapping
- `docs/hardware-wiring.md` - MAX3232 ↔ ESP32-S3 ↔ DB25 wiring guide
- `docs/esp-idf-getting-started.md` - ESP-IDF onboarding
