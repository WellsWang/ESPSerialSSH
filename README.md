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

- [ ] `idf.py build` succeeds with ESP-IDF v5.5.6
- [ ] `skuodi/libssh2_esp` 1.1.0 is downloaded and compiled
- [ ] Board boots and logs flash size 16 MB
- [ ] Board logs 8 MB octal PSRAM
- [ ] Heartbeat messages appear every 5 seconds
- [ ] `storage` partition is present in the partition table

## Documents

- `docs/requirements.md` - requirements baseline
- `docs/development-plan.md` - phased development plan
- `docs/test-plan.md` - test cases and acceptance mapping
- `docs/esp-idf-getting-started.md` - ESP-IDF onboarding
