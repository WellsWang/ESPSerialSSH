# 预编译固件

本目录包含 ESPSerialSSH 当前版本的产品固件，可直接烧录到 ESP32-S3-DevKitC-1 N16R8，无需先安装 ESP-IDF。

## 版本

| 项目 | 值 |
|---|---|
| 项目 | ESPSerialSSH |
| 固件版本字符串 | `6e4f371-dirty` |
| 代码基线 | P12，`7721fe3` |
| 文档提交 | `6e4f371` |
| 构建日期 | 2026-12-03 |
| 目标芯片 | ESP32-S3（rev v0.2） |
| Flash / PSRAM | 16 MB / 8 MB octal |
| 构建框架 | ESP-IDF v5.5.6 |
| 应用大小 | `0xf36d0`（997,072 字节）；factory 4 MB 分区剩余 76% |

关于 `-dirty`：构建时工作区还有未提交的硬件文档和 `PCB/` 目录（`docs/hardware-wiring.md`、`docs/hardware-io-and-wiring.md`、`PCB/`），这些文件不参与固件编译。固件代码本身对应 P12 基线 `7721fe3` 加文档提交 `6e4f371`。

## 文件清单

| 文件 | 大小 | 烧录地址 | 说明 |
|---|---:|---:|---|
| `bootloader.bin` | 20,464 B | `0x0` | ESP-IDF 二级引导程序 |
| `partition-table.bin` | 3,072 B | `0x8000` | 16 MB Flash 分区表 |
| `espserialssh.bin` | 997,072 B | `0x20000` | 应用固件（factory 分区） |
| `espserialssh-full.bin` | 1,128,144 B | `0x0` | 上述三者合并的整片镜像 |
| `SHA256SUMS.txt` | — | — | 四个二进制文件的 SHA256 |

分区布局（`firmware/partitions.csv`）：

```text
nvs        0x9000    64 KB    配置和主机密钥
phy_init   0x19000   4 KB     RF 校准
factory    0x20000   4 MB     应用固件
storage    0x420000  1 MB     日志/预留
```

## 烧录

先安装 Python 和 esptool（`pip install esptool`），确认设备管理器中开发板的串口，例如 `COM6`。

### 整片烧录（推荐）

```powershell
python -m esptool --chip esp32s3 -p COM6 -b 460800 write_flash `
  --flash_mode dio --flash_freq 80m --flash_size 16MB `
  0x0 espserialssh-full.bin
```

### 分文件烧录

```powershell
python -m esptool --chip esp32s3 -p COM6 -b 460800 write_flash `
  --flash_mode dio --flash_freq 80m --flash_size 16MB `
  0x0 bootloader.bin `
  0x8000 partition-table.bin `
  0x20000 espserialssh.bin
```

烧录完成后复位设备。调试控制台在 UART0（板载 USB 串口），默认 115200 8N1；终端串口是 UART1（GPIO17/18，经 MAX3232），默认 9600 8N1。

> 整片镜像只包含 bootloader、分区表和应用，不包含 NVS 中的配置。设备首次启动时会使用默认配置并自动打开菜单。

## 校验

在 PowerShell 中：

```powershell
Get-FileHash -Algorithm SHA256 *.bin
# 或
Get-Content SHA256SUMS.txt
```

也可以使用 `certutil`：

```powershell
certutil -hashfile espserialssh-full.bin SHA256
```

在 Linux/macOS 中：

```bash
sha256sum -c SHA256SUMS.txt
```

如果校验失败，请重新下载，不要烧录。

## 首次使用

1. GPIO5 终端型号选择：低/悬空 = VT100，接 3V3 = TeleVideo 910。Liberty Freedom 100 使用 TeleVideo 910。
2. 终端串口设为 9600 8N1、无流控、80×24。
3. 上电后未配置时会自动打开菜单；在 Network/SSH 页填写 Wi-Fi 和 SSH 参数。
4. `Save & exit` 保存并连接；之后上电会自动进入 shell。
5. 短按配置键打开菜单，长按 10 秒进入出厂复位确认。

完整使用说明见仓库根目录 `README.md`，从源码构建见 `docs/source-tree.md`。

## 许可证

本固件以 GNU General Public License v3.0 only（`GPL-3.0-only`）发布。完整文本见仓库根目录 `LICENSE`；对应源码见同一代码基线。第三方组件：ESP-IDF（Apache-2.0）、libssh2（BSD-3-Clause）、espressif/led_strip（Apache-2.0）。
