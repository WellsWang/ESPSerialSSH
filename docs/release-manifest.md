# 源码发布清单

本文给出发布 ESPSerialSSH 源码时需要包含的文件和目录，以及发布时可以排除的生成物和临时文件。

## 1. 发布标识

| 项目 | 值 |
|---|---|
| 项目名 | ESPSerialSSH |
| 版本基线 | P14 |
| 代码提交 | `0e09d4a` |
| 文档提交 | `0e09d4a` |
| 发布日期 | 2026-12-21 |
| 固件目标 | ESP32-S3-DevKitC-1 N16R8 |
| 构建框架 | ESP-IDF v5.5.6 |
| 许可证 | GNU General Public License v3.0 only（`GPL-3.0-only`） |

## 2. 源码发布包含清单

### 2.1 仓库根目录

```text
README.md
LICENSE
.gitignore
```

说明：

- `README.md`：项目用途、硬件、构建、烧录、配置和许可证说明。
- `LICENSE`：GNU GPLv3 完整文本。
- `.gitignore`：排除构建产物、生成配置和临时文件。

### 2.2 文档目录 `docs/`

```text
docs/requirements.md
docs/development-plan.md
docs/development-framework-plan.md
docs/test-plan.md
docs/development-record.md
docs/source-modules.md
docs/source-tree.md
docs/release-manifest.md
docs/esp-idf-getting-started.md
docs/hardware-wiring.md
docs/hardware-io-and-wiring.md
docs/tvi910.terminfo
```

说明：`hardware-wiring.md` 与 `hardware-io-and-wiring.md` 已纳入版本控制，随源码发布；硬件设计源文件位于 `pcb/`，3D 模型位于 `3Dmodel/`。

### 2.3 固件目录 `firmware/`

产品构建必需：

```text
firmware/CMakeLists.txt
firmware/partitions.csv
firmware/sdkconfig.defaults
firmware/sdkconfig.app
firmware/dependencies.lock
firmware/main/CMakeLists.txt
firmware/main/idf_component.yml
firmware/main/Kconfig.projbuild
```

产品源码：

```text
firmware/main/main.c
firmware/main/ring_buffer.c
firmware/main/ring_buffer.h
firmware/main/terminal_uart.c
firmware/main/terminal_uart.h
firmware/main/board_button.c
firmware/main/board_button.h
firmware/main/board_led.c
firmware/main/board_led.h
firmware/main/logbuf.c
firmware/main/logbuf.h
firmware/main/config.c
firmware/main/config.h
firmware/main/config_store.c
firmware/main/config_store.h
firmware/main/menu.c
firmware/main/menu.h
firmware/main/menu_port.c
firmware/main/term_profile.c
firmware/main/term_profile.h
firmware/main/term_strap.c
firmware/main/term_strap.h
firmware/main/term_input.c
firmware/main/term_input.h
firmware/main/term_probe.c
firmware/main/term_probe.h
firmware/main/vt100.c
firmware/main/vt100.h
firmware/main/vt100_charset.c
firmware/main/vt100_charset.h
firmware/main/wifi_util.c
firmware/main/wifi_util.h
firmware/main/wifi_manager.c
firmware/main/wifi_manager.h
firmware/main/ssh_util.c
firmware/main/ssh_util.h
firmware/main/ssh_client.c
firmware/main/ssh_client.h
firmware/main/ssh_session.c
firmware/main/ssh_session.h
firmware/main/uart_selftest.c
firmware/main/uart_selftest.h
firmware/main/uart_soak.c
firmware/main/uart_soak.h
```

测试源码（建议随源码发布，便于复现测试；不进入产品固件）：

```text
firmware/main/config_test.c
firmware/main/menu_test.c
firmware/main/wifi_test.c
firmware/main/vt100_test.c
firmware/main/ssh_test.c
firmware/main/term_profile_test.c
firmware/main/term_input_test.c
firmware/main/ssh_selftest.c
firmware/main/ssh_selftest.h
```

测试/台架构建配置（可选，不进入产品固件）：

```text
firmware/sdkconfig.cfgtest
firmware/sdkconfig.menutest
firmware/sdkconfig.sshtest
firmware/sdkconfig.wifisoak
firmware/sdkconfig.soak
firmware/sdkconfig.echo
firmware/sdkconfig.menu
firmware/sdkconfig.session
firmware/sdkconfig.probe
firmware/sdkconfig.wdttest
```

### 2.4 工具目录 `tools/`

```text
tools/menu_probe.py
tools/rs232_echo_test.py
tools/serial_capture.py
tools/session_probe.py
tools/termtris.py
tools/termtris2.py
```

这些脚本用于菜单抓屏、RS-232 回环、串口抓流和会话驱动，不参与固件编译。`termtris.py` 和 `termtris2.py` 是两个不同版本的终端俄罗斯方块游戏，可在 Freedom 100 / VT100 终端中运行，用于测试 curses 显示、键盘输入和终端兼容性。

### 2.5 预编译固件目录 `binary/`

```text
binary/README.md
binary/espserialssh.bin
binary/bootloader.bin
binary/partition-table.bin
binary/espserialssh-full.bin
binary/SHA256SUMS.txt
```

各文件含义和烧录地址见 `binary/README.md`。

### 2.6 硬件设计与 3D 模型

```text
pcb/src/ESPSSHtty.eprj2
pcb/src/Schematic.pdf
pcb/BOM/InteractiveBOM.html
pcb/Gerber/Gerber.zip
3Dmodel/src/README.md
3Dmodel/src/upper.sc
3Dmodel/src/bottom.sc
3Dmodel/src/button.sc
3Dmodel/step/upper.step
3Dmodel/step/bottom.step
3Dmodel/step/button.step
```

`pcb/` 是硬件设计资料（EasyEDA Pro 工程、原理图、Interactive BOM 和 Gerber），不参与固件编译。`3Dmodel/src/` 中的 `.sc` 文件是 SolidCraft 源文件，需要使用 SolidCraft 软件打开；`3Dmodel/step/` 是导出的 STEP 模型。发布前应确认其中不包含个人账号、密钥或供应商私有资料。

## 3. 不进入源码发布包的内容

| 路径/文件 | 原因 |
|---|---|
| `firmware/build/` | CMake/Ninja 构建输出 |
| `firmware/build-*/` | 各种测试配置的构建输出 |
| `firmware/managed_components/` | 组件管理器自动下载，可由 `idf_component.yml` + `dependencies.lock` 恢复 |
| `firmware/sdkconfig` | 构建时由 defaults + 片段生成 |
| `firmware/*.log` | 历史测试日志 |
| `firmware/p1-*.log`、`p2-*.log` 等 | 阶段测试记录，保留在开发环境即可 |
| `.vscode/` | 个人编辑器配置 |
| `*.pyc`、`__pycache__/` | Python 缓存 |
| `.sdk/`、临时目录 | 组件管理器/工具缓存 |
| 任何包含真实 Wi-Fi/SSH 密码的文件 | 安全 |

注意：`firmware/build-app/espserialssh.bin`、`bootloader.bin`、`partition-table.bin` 是构建产物；如果要随源码提供，应复制到 `binary/` 并附带版本说明，而不是直接发布整个 `build-app/`。

## 4. 预编译固件清单

| 文件 | 烧录地址 | 说明 |
|---|---:|---|
| `binary/bootloader.bin` | `0x0` | ESP-IDF 二级引导程序 |
| `binary/partition-table.bin` | `0x8000` | 16 MB 分区表 |
| `binary/espserialssh.bin` | `0x20000` | 应用固件（factory 分区） |
| `binary/espserialssh-full.bin` | `0x0` | 以上三者合并的整片镜像，适合一次性烧录 |
| `binary/SHA256SUMS.txt` | — | 校验和 |

单独烧录：

```powershell
python -m esptool --chip esp32s3 -p COMx -b 460800 write_flash `
  --flash_mode dio --flash_freq 80m --flash_size 16MB `
  0x0 binary/bootloader.bin `
  0x8000 binary/partition-table.bin `
  0x20000 binary/espserialssh.bin
```

整片烧录：

```powershell
python -m esptool --chip esp32s3 -p COMx -b 460800 write_flash `
  --flash_mode dio --flash_freq 80m --flash_size 16MB `
  0x0 binary/espserialssh-full.bin
```

## 5. 第三方组件和许可证

| 组件 | 版本 | 许可证 | 用途 |
|---|---|---|---|
| ESP-IDF | v5.5.6 | Apache-2.0（含部分 BSD/MIT 组件） | 芯片 SDK、FreeRTOS、Wi-Fi、NVS、UART |
| `skuodi/libssh2_esp` | 1.1.0 | BSD-3-Clause | SSH 协议实现 |
| `espressif/led_strip` | 3.1.1 | Apache-2.0 | WS2812/RMT 驱动 |

发布时：

- 根目录提供 `LICENSE`（GPLv3 全文）。
- 在 README 或本清单中保留第三方组件名称、版本和许可证。
- 如果分发二进制，建议同时提供本清单和第三方许可证文本；至少不要删除组件包中的版权声明。
- GPLv3 与上述 BSD-3-Clause、Apache-2.0 组件兼容；Apache-2.0 的专利条款和 NOTICE 要求应按组件原样保留。

## 6. 打包步骤

在确认工作区干净、测试通过后，用 Git 归档可以避免把构建产物和日志带进发布包：

```powershell
cd "D:\WellsCloudDisk\Projects\ESP8266 Projects\ESPSerialSSH"
git status
git archive --format=zip --prefix=ESPSerialSSH-0e09d4a/ -o ESPSerialSSH-0e09d4a-src.zip HEAD
```

如果 `binary/`、`pcb/`、`3Dmodel/` 或未跟踪的硬件文档需要一起发布，先把它们加入版本控制并提交，再重新执行 `git archive`。不要用“压缩整个工作目录”的方式发布，否则会把 `build-*`、`managed_components/`、日志和本机 `sdkconfig` 一并带出。

发布前检查：

```powershell
# 1. 工作区没有意外修改
git status --short

# 2. 归档中不包含构建产物和日志
#    解压后检查不存在 build*/、managed_components/、*.log

# 3. 从归档重新构建产品固件
cd firmware
idf.py -B build-app -DSDKCONFIG=build-app/sdkconfig `
        -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.app" build

# 4. 宿主回归（可选）
#    按 docs/source-modules.md 的测试映射编译并运行各 *_test.c
```

## 7. 发布验收清单

- [ ] `README.md`、`LICENSE` 在根目录。
- [ ] `docs/` 包含需求、开发计划、测试计划、开发记录、模块说明、源码目录、发布清单。
- [ ] `firmware/` 可从干净目录构建出产品模式。
- [ ] `binary/` 中的固件版本与源码提交一致，并附 SHA256。
- [ ] 归档中无 `build*/`、`managed_components/`、`sdkconfig`、`*.log`。
- [ ] 无真实 Wi-Fi/SSH 密码、主机密钥或个人信息。
- [ ] 第三方组件版权和许可证信息保留。
- [ ] 在真实 Freedom 100 上完成 shell、菜单、apt 安装回归。
