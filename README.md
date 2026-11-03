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

## Documents

- `docs/requirements.md` - requirements baseline
- `docs/development-plan.md` - phased development plan
- `docs/test-plan.md` - test cases and acceptance mapping
- `docs/esp-idf-getting-started.md` - ESP-IDF onboarding
