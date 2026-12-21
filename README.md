# ESPSerialSSH

ESPSerialSSH 是一个 **RS-232 串口终端到 SSH 的硬件网关**。它运行在 ESP32-S3 上，通过 Wi-Fi 连接 SSH 服务器，把一台老式串口终端（Liberty Freedom 100 / TeleVideo 910，或 VT100 兼容终端）变成可用的现代 SSH 终端。

```text
Liberty Freedom 100 ──RS-232── MAX3232 ──UART1── ESP32-S3 ──Wi-Fi── SSH server
```

设备上电后自动连接 Wi-Fi 和 SSH，在终端上打开交互式 shell；短按配置键可随时挂起 shell、打开本地配置菜单，完成 Wi-Fi、SSH、串口和系统设置。

## 主要功能

- **SSH 客户端**：基于 libssh2，支持密码认证、keyboard-interactive 回退、PTY、keepalive、命令执行。
- **主机密钥保护**：SHA256 指纹 + TOFU（首次信任），主机密钥变化时阻止连接；可在菜单中查看/忘记。
- **交互式 shell**：UART1 ↔ SSH 通道双向桥接，支持 Ctrl+C 等控制字符，断线自动重连。
- **本地配置菜单**：80×24/132×24 ASCII 菜单，五个配置页 + 日志/诊断/保存/丢弃，密码遮罩，空闲超时。
- **终端适配**：VT100 过滤模式和 TeleVideo 910 原生透传模式；UTF-8 降级、DEC 图形、颜色/OSC/DCS 过滤。
- **Freedom 100 真机适配**：方向键、RUB OUT、F1–F10、换行/滚屏、底行右单元格、`ESC G`、DECSC/DECRC 等专有行为。
- **诊断与恢复**：32 行日志环、诊断页、复位原因、10 秒任务看门狗、上电按住时的 9600–115200 救援扫描。
- **状态灯与按键**：WS2812 指示连接/会话/菜单/错误；短按开菜单，长按 10 秒出厂复位。

## 硬件

| 项目 | 规格 |
|---|---|
| 主控 | ESP32-S3-DevKitC-1 N16R8（16 MB Flash，8 MB 八线 PSRAM） |
| 终端 | Liberty Freedom 100（TeleVideo 910 兼容）或 VT100 兼容终端 |
| 电平转换 | MAX3232（TTL ↔ RS-232） |
| 终端串口 | UART1，默认 9600 8N1，TX=GPIO17，RX=GPIO18 |
| 配置按键 | GPIO4，低有效，内部上拉 |
| 状态灯 | 板载 WS2812，GPIO48（可用 `-1` 禁用） |
| 终端型号选择 | GPIO5：低/悬空 = VT100，接 3V3 = TeleVideo 910 |
| 调试控制台 | UART0，GPIO43/44，经板载 CH343 的 USB 串口 |

详细接线、MAX3232/DB25 引脚和电源设计见：

- `docs/hardware-wiring.md`
- `docs/hardware-io-and-wiring.md`

## 软件架构

```text
app_main
 ├─ config / config_store       配置模型 + NVS 双槽持久化
 ├─ menu / menu_port            ASCII 菜单，按钮打开，挂起 shell
 ├─ ssh_client / ssh_session    libssh2 连接、PTY、双向桥接、重连
 ├─ vt100 / term_profile        终端适配、TVI910 原生透传、光标模型
 ├─ term_input                  Freedom 100 键盘 → 标准序列
 ├─ terminal_uart                UART1 驱动、4 KB RX/TX 环、统计
 ├─ wifi_manager                Wi-Fi STA、扫描、退避重连
 └─ board_button / board_led    按键、WS2812 状态灯
```

更详细的模块职责、接口和数据流见 `docs/source-modules.md`。

## 仓库结构

```text
README.md                 项目说明、构建、烧录、许可证
LICENSE                   GNU GPLv3 全文
docs/                     需求、计划、测试、开发记录、模块/目录/发布文档
firmware/                 产品固件（ESP-IDF 工程）
  main/                   应用源码
  partitions.csv          16 MB 分区表
  sdkconfig.defaults      板级/项目默认配置
  sdkconfig.app           产品模式配置片段
binary/                   预编译固件（bootloader/分区表/应用/整片镜像）
pcb/                      硬件设计源文件、原理图 PDF、Gerber 和 Interactive BOM
3Dmodel/                  外壳 3D 模型：SolidCraft 源文件与 STEP 导出件
tools/                    串口测试脚本和终端俄罗斯方块游戏
```

### 目录与文件说明

| 路径 | 说明 |
|---|---|
| `binary/` | 当前版本的预编译固件。`bootloader.bin`、`partition-table.bin`、`espserialssh.bin` 可分别烧录；`espserialssh-full.bin` 是三者合并的整片镜像；`SHA256SUMS.txt` 为校验和，详细说明见 `binary/README.md`。 |
| `pcb/src/ESPSSHtty.eprj2` | EasyEDA Pro（嘉立创EDA专业版）PCB 工程源文件，可用对应 EDA 软件打开编辑。 |
| `pcb/src/Schematic.pdf` | 原理图 PDF，便于直接查看电路连接。 |
| `pcb/BOM/InteractiveBOM.html` | 交互式物料清单（Interactive BOM），用浏览器打开可对照 PCB 查看元件位置和型号。 |
| `pcb/Gerber/Gerber.zip` | 制板文件包（Gerber），可提交给 PCB 厂商打样。 |
| `3Dmodel/src/*.sc` | 外壳 3D 模型源文件（`upper.sc`、`bottom.sc`、`button.sc`），**需要使用 SolidCraft 软件打开和编辑**。 |
| `3Dmodel/step/*.step` | 由源文件导出的标准 STEP 模型（`upper.step`、`bottom.step`、`button.step`），可用于其他 CAD 软件查看或 3D 打印。 |
| `tools/termtris.py` | 终端俄罗斯方块游戏（经典版），使用 Python `curses`，适合在 Freedom 100 / VT100 终端中测试显示和按键。 |
| `tools/termtris2.py` | 终端俄罗斯方块游戏（增强版，支持颜色/字符集选择、`--ascii`、`--seed` 等命令行选项），同样用于终端兼容性和交互测试。 |
| `tools/menu_probe.py`、`session_probe.py`、`serial_capture.py`、`rs232_echo_test.py` | 菜单抓屏、SSH 会话、串口抓流和 RS-232 回环测试脚本。 |

终端游戏运行示例（在已连接终端/SSH shell 中）：

```bash
python3 tools/termtris.py
python3 tools/termtris2.py          # 需要单色/ASCII 字符集时加 --ascii
```

两款游戏的控制键基本一致：`W/A/S/D` 旋转和移动，空格硬降，`P` 暂停，`R` 重新开始，`Q` 退出；方向键也可用于移动和旋转。运行环境需要支持 `curses` 的终端（例如 80×24 的 TeleVideo 910）。

产品源码和构建文件的完整说明见 `docs/source-tree.md`；发布清单见 `docs/release-manifest.md`。

## 构建

### 1. 环境要求

- ESP-IDF **v5.5.6**
- Python 3（ESP-IDF 自带虚拟环境）
- Windows PowerShell（或等效 shell）
- 首次构建需要联网下载 `skuodi/libssh2_esp` 和 `espressif/led_strip`

本机 EIM 安装示例：

```powershell
& "C:\Espressif\tools\Microsoft.v5.5.6.PowerShell_profile.ps1"
```

> 不要使用该安装目录下的 `export.ps1`：它按 `%USERPROFILE%\.espressif` 查找 Python 环境，而 EIM 把环境放在 `C:\Espressif\tools\python\v5.5.6\venv`。

### 2. 构建产品固件（推荐）

产品模式必须同时使用 `sdkconfig.defaults` 和 `sdkconfig.app`；只用默认配置会得到回环自检/回显固件，而不是 SSH 网关。

```powershell
cd firmware

# 首次构建/切换目标时执行一次
idf.py -B build-app -DSDKCONFIG=build-app/sdkconfig `
        -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.app" `
        set-target esp32s3

# 编译
idf.py -B build-app -DSDKCONFIG=build-app/sdkconfig `
        -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.app" `
        build
```

构建产物：

```text
firmware/build-app/espserialssh.bin          应用固件
firmware/build-app/bootloader/bootloader.bin 引导程序
firmware/build-app/partition_table/partition-table.bin
firmware/build-app/espserialssh.elf          带符号 ELF（调试用）
```

### 3. 其他构建配置（测试/台架）

这些配置不是产品固件，仅用于测试：

| 配置片段 | 用途 |
|---|---|
| `sdkconfig.session` | 仅 SSH shell，无菜单 |
| `sdkconfig.menu` | 仅菜单 |
| `sdkconfig.echo` | UART1 回显 |
| `sdkconfig.soak` | UART 持续回环浸泡 |
| `sdkconfig.cfgtest` | 配置/NVS 测试（破坏性） |
| `sdkconfig.menutest` | 菜单/Wi-Fi/VT100/SSH/终端宿主测试 |
| `sdkconfig.sshtest` | SSH 集成测试 |
| `sdkconfig.wifisoak` | Wi-Fi 断线恢复测试 |
| `sdkconfig.probe` | 终端校准探针 |
| `sdkconfig.wdttest` | 看门狗自测 |

示例：

```powershell
idf.py -B build-session -DSDKCONFIG=build-session/sdkconfig `
        -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.session" build
```

## 烧录

### 从源码烧录

连接开发板的 USB 数据线，确认设备管理器中的串口（例如 `COM6`，CH343），然后：

```powershell
cd firmware
idf.py -B build-app -p COM6 flash
```

查看启动日志：

```powershell
idf.py -B build-app -p COM6 monitor
```

退出 monitor：`Ctrl+]`。

### 烧录预编译固件

`binary/` 目录包含当前版本的 bootloader、分区表、应用固件和整片镜像。单独烧录：

```powershell
python -m esptool --chip esp32s3 -p COM6 -b 460800 write_flash `
  --flash_mode dio --flash_freq 80m --flash_size 16MB `
  0x0 binary/bootloader.bin `
  0x8000 binary/partition-table.bin `
  0x20000 binary/espserialssh.bin
```

或整片烧录：

```powershell
python -m esptool --chip esp32s3 -p COM6 -b 460800 write_flash `
  --flash_mode dio --flash_freq 80m --flash_size 16MB `
  0x0 binary/espserialssh-full.bin
```

文件说明和校验和见 `binary/README.md`。

## 首次配置

1. **确认终端型号跳线**：GPIO5 低/悬空选 VT100，接 3V3 选 TeleVideo 910。Freedom 100 使用 TeleVideo 910。
2. **设置终端串口**：默认 9600 8N1，无流控，80×24。
3. **上电**：未配置时菜单会自动打开；已配置时直接连接 Wi-Fi 和 SSH。
4. **Network 页**：填写 SSID、密码；DHCP 默认开启，也可设置静态 IP/掩码/网关/DNS/主机名。
5. **SSH 页**：填写主机、端口（默认 22）、用户名、密码；主机密钥策略默认 TOFU；可先用 `Test connection` 验证。
6. **Serial / Terminal 页**：确认波特率、数据位、校验、停止位、列数、换行/退格/UTF-8 策略。
7. **System 页**：设备名、菜单超时、日志级别、状态 LED。
8. **Save & exit**：保存到 NVS，应用 Wi-Fi 设置并在需要时重新连接 SSH。

菜单操作：

- 数字键跳转到对应条目；`Enter` 编辑/进入。
- 上/下移动，左/右修改枚举或数值，`Esc` 返回。
- `Ctrl+L`（VT100）或 `Ctrl+R`（TVI910）强制整屏重绘。
- 密码输入和显示均为遮罩；校验失败时编辑框保持打开并显示原因。
- 空闲超时（默认 600 秒）会丢弃未保存修改并关闭菜单。

## 日常使用

| 操作 | 行为 |
|---|---|
| 上电 | Wi-Fi → SSH → shell；LED 蓝色慢闪 → 绿色常亮 |
| 短按配置键 | 挂起 shell，打开菜单，LED 黄色；退出后恢复 shell |
| 长按 10 秒 | 打开出厂复位确认 |
| 上电时按住 | 依次以 9600/19200/38400/57600/115200 打印救援横幅，然后打开菜单 |
| SSH 断开 | 自动按 5/10/30/60 秒退避重连；认证/主机密钥错误时停止重试 |
| 菜单中保存 Wi-Fi | 立即重新应用 Wi-Fi；SSH 设置变化后会话任务重新连接 |

状态灯：

| 颜色/效果 | 含义 |
|---|---|
| 蓝色慢闪 | 启动、Wi-Fi/SSH 连接中 |
| 蓝色常亮 | 网络就绪，等待 shell |
| 绿色常亮 | shell 运行中 |
| 黄色常亮 | 菜单打开 |
| 红色慢闪 | 连接/认证失败 |
| 绿色快闪 900 ms | 按键反馈 |

SSH 主机密钥：

- 首次连接（TOFU）：保存服务器指纹到 NVS。
- 后续连接：指纹不一致时阻止连接并显示双方指纹。
- 菜单 `SSH -> Forget host key` 可清除；出厂复位也会清除。
- 严格策略下，未保存过指纹的主机将被拒绝。

## 诊断

- 菜单 `Diagnostics`：固件版本、uptime、空闲/最小堆、PSRAM、Wi-Fi 状态/IP/RSSI/重连次数、SSH 会话与字节数、UART1 错误、VT100 过滤计数、配置槽、终端型号。
- 菜单 `Logs`：最近 32 行日志，上/下滚动，`C` 清空。
- 启动日志包含复位原因（power-on、task watchdog、panic 等）。
- 任务看门狗 10 秒，挂死任务会 panic 并重启。
- 终端波特率未知时，上电按住按键进入救援扫描。

常见问题：

| 现象 | 检查 |
|---|---|
| 终端无显示 | 波特率是否为 9600 8N1；GPIO5 是否正确；MAX3232 供电和 DB25 接线 |
| 菜单方向键无效 | 终端型号是否选对；Freedom 100 方向键是 `^K/^V/^H/^L` |
| SSH 一直失败 | 菜单 `Test connection` 查看错误；确认主机/端口/用户名/密码 |
| 提示主机密钥不匹配 | 服务器重装或换机后指纹变化；确认后 `Forget host key` 再连 |
| Wi-Fi 连不上 | 检查 SSID/密码/信号；认证失败会停止重试，修改后保存 |
| 输出花屏/滚屏 | 确认使用 TeleVideo 910 配置；检查终端固件版本和 `docs/tvi910.terminfo` |
| 上电一直进菜单 | 配置未完成或按键被按住；检查按键和保存状态 |

## 安全说明

- 当前版本**未启用 Flash/NVS 加密**。能物理接触设备的人可以读取保存的 Wi-Fi 和 SSH 密码。请把设备放在可信位置，或后续版本启用 NVS 加密。
- 仅支持密码认证，尚不支持 SSH 私钥认证。
- 设备同一时间只维护一个 SSH 会话。
- 配置密码不会出现在日志和诊断摘要中；菜单输入和显示均使用遮罩。
- 发布源码或日志前，确认其中不包含真实 Wi-Fi/SSH 密码、主机密钥或个人信息。

## 文档

- `docs/requirements.md` — 需求基线
- `docs/development-plan.md` — 分阶段开发计划
- `docs/test-plan.md` — 测试计划和验收映射
- `docs/development-record.md` — P0–P14 开发记录、缺陷根因和验证结果
- `docs/source-modules.md` — 每个模块的代码说明
- `docs/source-tree.md` — 产品固件源码目录和文件说明
- `docs/release-manifest.md` — 源码/二进制发布清单
- `docs/hardware-wiring.md` — MAX3232 ↔ ESP32-S3 ↔ DB25 接线
- `docs/hardware-io-and-wiring.md` — GPIO 分配、模块选型和电源设计
- `docs/esp-idf-getting-started.md` — ESP-IDF 安装与入门
- `docs/tvi910.terminfo` — Freedom 100/TeleVideo 910 的 terminfo

## 许可证

本项目采用 **GNU General Public License v3.0 only**（SPDX：`GPL-3.0-only`）。

```text
Copyright (C) 2026 ESPSerialSSH contributors

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, version 3 of the License.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.
```

完整许可证文本见根目录 `LICENSE`。分发修改后的固件或二进制时，必须同时提供对应的完整源码（GPLv3 第 3 条/第 6 条要求）。

### 第三方组件

| 组件 | 版本 | 许可证 |
|---|---|---|
| ESP-IDF | v5.5.6 | Apache-2.0（含部分 BSD/MIT 组件） |
| `skuodi/libssh2_esp` | 1.1.0 | BSD-3-Clause |
| `espressif/led_strip` | 3.1.1 | Apache-2.0 |

第三方组件的版权和许可证声明应随源码/二进制一起保留。详见 `docs/release-manifest.md`。

## 版本状态

- 当前版本：P14（代码基线 P12 `7721fe3` + P13/P14 修复）
- 目标硬件：ESP32-S3-DevKitC-1 N16R8
- 终端：Liberty Freedom 100 / TeleVideo 910，VT100 兼容终端
- 开发框架：ESP-IDF v5.5.6
- 验证：宿主 523 项断言、设备端配置/UART/Wi-Fi/SSH 测试、Freedom 100 真机 shell/menu/apt/termtris 回归均通过
