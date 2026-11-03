# ESP-IDF 入门与本项目实施计划

| 项目 | 内容 |
|---|---|
| 文档版本 | v0.1 |
| 日期 | 2026-11-02 |
| 适用对象 | 没有 ESP-IDF 经验、准备开发 ESPSerialSSH 的开发者 |
| 关联文档 | `docs/requirements.md`、`docs/development-framework-plan.md` |
| 推荐版本 | **ESP-IDF v5.5.6** + VS Code ESP-IDF 扩展 |
| 目标芯片 | ESP32-S3 |

---

## 1. 结论：本项目建议使用 ESP-IDF

项目已确认是开源项目，Arduino IDE 不是必须的。综合本项目的特点，**ESP-IDF 比 Arduino IDE 更合适**：

| 需求 | ESP-IDF 的优势 |
|---|---|
| SSH 客户端 | 可直接使用 `libssh2` 组件，许可证为 BSD-3，适合开源项目 |
| 串口流控/缓冲 | 原生 UART 驱动，RTS/CTS、XON/XOFF、环形缓冲都可精细控制 |
| 内存/任务 | 原生 FreeRTOS，任务栈、优先级、队列、看门狗都可调 |
| 配置存储 | 原生 NVS，可配合 Flash 加密/NVS 加密 |
| Wi-Fi | 原生 `esp_wifi`，事件驱动，重连和状态管理清晰 |
| 调试 | `idf.py monitor`、core dump、JTAG、`idf.py size` 等工具完整 |
| 构建/CI | CMake + Ninja，组件化，依赖可锁定，适合 GitHub Actions |
| 底层参数 | `idf.py menuconfig` 可调 mbedTLS、LWIP、Wi-Fi 缓冲、分区表等 |

Arduino IDE 仍然可以作为快速原型工具，但不建议作为本项目的最终开发环境。

> 如果你以后想用 Arduino API，也可以在 ESP-IDF 中把 Arduino 作为 component 使用；但本项目不需要这样做。

---

## 2. 版本选择：为什么先选 v5.5.6，而不是 v6.1

截至 2026-11，ESP-IDF 最新稳定版是 **v6.1**，但本项目首版建议使用 **v5.5.6**：

| 因素 | v5.5.6 | v6.1 |
|---|---|---|
| 稳定性 | 成熟稳定，补丁版本持续更新 | 较新，v6.x 有较多 breaking changes |
| mbedTLS | 3.x | 4.1 / PSA |
| libssh2 兼容性 | 与 libssh2 1.11.1 兼容性更稳 | mbedTLS 4.x 可能带来兼容风险 |
| 社区示例 | 大量教程和第三方组件基于 5.x | 新资料相对少 |
| 支持周期 | 仍在支持期内 | 最新，但在服务期内 |

**建议：**

- 首版使用 **ESP-IDF v5.5.6**；
- 等 SSH、VT100、菜单都稳定后，再评估是否迁移到 v6.x；
- 不要在项目初期同时追新版本和学新框架。

---

## 3. Windows 安装步骤

### 3.1 当前环境检查

你的机器上目前：

- 已安装 Git；
- 已安装 VS Code；
- 系统 Python 为 3.14；
- 尚未安装 ESP-IDF。

ESP-IDF 官方推荐使用 **EIM（ESP-IDF Installation Manager）** 安装。EIM 会管理自己的 Python、工具链和构建工具，不建议依赖系统 Python 3.14。

### 3.2 安装 EIM

任选一种：

**方式 A：winget（推荐）**

```powershell
winget install Espressif.EIM
```

**方式 B：下载安装包**

打开 <https://dl.espressif.com/dl/eim/>，下载 Windows 安装包。

### 3.3 使用 EIM 安装 ESP-IDF v5.5.6

**图形界面：**

1. 打开 EIM；
2. 选择 `New Installation`；
3. 选择 `Custom Installation`（不要用 Easy，默认可能装最新 v6.1）；
4. 选择版本 `v5.5.6`；
5. 安装路径建议使用短路径，例如 `D:\Espressif` 或 `C:\Espressif`；
6. 不要放在包含中文或空格的路径下；
7. 等待工具链安装完成。

**命令行：**

```powershell
eim install -i v5.5.6
```

安装完成后，EIM 通常会提供：

- `idf.py` 可用的终端快捷方式；
- VS Code 扩展可识别的 IDF 路径；
- 工具链路径（编译器、CMake、Ninja、Python）。

### 3.4 配置 VS Code

1. 在 VS Code 扩展市场安装 **ESP-IDF Extension**（发布者：Espressif Systems）；
2. 打开命令面板（`Ctrl+Shift+P`）；
3. 运行 `ESP-IDF: Configure ESP-IDF Extension`；
4. 选择 `Use existing setup`；
5. 选择 EIM 安装的 ESP-IDF 路径（例如 `D:\Espressif\frameworks\esp-idf-v5.5.6`）；
6. 选择对应的工具链和 Python 路径；
7. 保存配置。

> 如果扩展自动检测失败，优先使用 EIM 提供的“ESP-IDF PowerShell”终端，先确认 `idf.py --version` 能正常运行，再回到 VS Code 配置。

### 3.5 验证安装

打开 ESP-IDF 终端，执行：

```powershell
idf.py --version
```

应输出类似：

```text
ESP-IDF v5.5.6
```

如果命令不存在，说明当前终端没有加载 ESP-IDF 环境。请使用 EIM 创建的快捷方式，或手动运行 EIM 提供的 `export.ps1`/`idf_cmd_init.bat`。

---

## 4. 第一个 ESP-IDF 项目

### 4.1 用示例项目入门

不要一开始就从空项目写起。先用官方 `hello_world` 熟悉流程：

```powershell
cd D:\WellsCloudDisk\Projects\ESP8266 Projects\ESPSerialSSH
mkdir firmware
cd firmware
idf.py create-project hello_world
cd hello_world
idf.py set-target esp32s3
idf.py build
```

连接开发板，确认串口端口（例如 `COM5`），然后：

```powershell
idf.py -p COM5 flash monitor
```

退出监视器：`Ctrl+]`。

### 4.2 需要理解的项目结构

```text
hello_world/
├─ CMakeLists.txt          # 项目级 CMake，定义项目名和 include 目录
├─ main/
│  ├─ CMakeLists.txt       # 组件级 CMake，注册源文件
│  └─ hello_world.c        # app_main()
├─ sdkconfig               # 当前配置（由 menuconfig 生成）
├─ sdkconfig.defaults      # 默认配置（建议提交到 Git）
└─ build/                  # 构建输出，不提交
```

关键概念：

| 概念 | 说明 |
|---|---|
| `app_main()` | ESP-IDF 的入口，相当于 Arduino 的 `setup()`；但它返回后程序继续运行 |
| 组件（component） | ESP-IDF 的代码复用单位，每个组件有自己的 `CMakeLists.txt` |
| `idf.py menuconfig` | 配置 `sdkconfig`，包括 Wi-Fi、mbedTLS、FreeRTOS、分区表等 |
| `sdkconfig.defaults` | 项目默认配置，优先级低于 `sdkconfig`，适合提交到 Git |
| 分区表 | 定义 app、NVS、OTA、存储等区域；SSH 库较大时需要调整 |
| `ESP_LOGI/W/E` | 日志宏，比 `printf` 更适合固件 |

### 4.3 常用命令

```powershell
idf.py set-target esp32s3          # 设置目标芯片
idf.py menuconfig                  # 图形化配置
idf.py build                       # 编译
idf.py -p COM5 flash               # 烧录
idf.py -p COM5 monitor             # 串口监视
idf.py -p COM5 flash monitor       # 烧录并监视
idf.py size                        # 查看固件大小
idf.py size-components             # 查看各组件占用
idf.py partition-table             # 查看分区表
idf.py erase-flash                 # 擦除整片 Flash
idf.py fullclean                   # 清理构建
```

---

## 5. 针对本项目的学习路径

建议按下面的顺序学习，每一步都做一个可运行的小实验，不要一次写完整项目。

### L0：安装与 Hello World

**目标：** 能编译、烧录、看日志。

验收：

- `idf.py build` 成功；
- `idf.py flash monitor` 能看到 `Hello world!`；
- 知道如何退出 monitor、如何查看 COM 端口。

### L1：GPIO 按键与 LED

**目标：** 理解 GPIO、消抖、FreeRTOS 任务。

实验：

- 按键接 GPIO4 到 GND，内部上拉；
- 按下时打印日志；
- 板载 RGB LED 闪烁；
- 用 `xTaskCreate()` 创建独立 LED 任务。

验收：

- 按键不抖动误触发；
- LED 任务不阻塞其他任务。

### L2：UART 回环与流控

**目标：** 掌握本项目最核心的串口通路。

实验：

- 使用 UART1，TX=GPIO17，RX=GPIO18；
- 9600 8N1 回环：PC 发送字符，开发板原样返回；
- 改成 115200；
- 配置 RTS/CTS（GPIO5/GPIO6），用 `uart_set_hw_flow_ctrl()`；
- 测试持续发送大文件，观察是否丢数据。

验收：

- 115200 下持续吞吐 ≥ 11.5 KB/s；
- 缓冲区满时不会静默丢数据；
- 能读取 UART 错误计数。

### L3：NVS 配置保存

**目标：** 保存 Wi-Fi/SSH/串口参数。

实验：

- 用 `nvs_flash_init()` 初始化；
- 用 `nvs_set_str()` / `nvs_get_str()` 保存 SSID；
- 保存结构体（带版本号和 CRC）；
- 实现恢复出厂设置。

验收：

- 断电重启后配置仍在；
- 配置损坏时能回退默认值；
- 密码不打印到日志。

### L4：Wi-Fi 扫描与连接

**目标：** 连接路由器并获取 IP。

实验：

- 用 `esp_wifi` 初始化 STA；
- 扫描周围 AP，打印 SSID/RSSI/加密方式；
- 连接 WPA2 网络；
- 处理 `WIFI_EVENT` 和 `IP_EVENT`；
- 断线重连。

验收：

- 能显示 IP；
- 拔掉路由器后能重连；
- 不影响 UART 任务。

### L5：TCP 客户端

**目标：** 为 SSH 打基础。

实验：

- 用 BSD socket 连接 `example.com:80`；
- 发送 HTTP 请求，读取响应；
- 设置连接超时；
- 处理 DNS 解析失败。

验收：

- 能连接、发送、接收、关闭；
- 超时不会卡死任务。

### L6：libssh2 执行远程命令

**目标：** 跑通 SSH 握手、主机密钥、密码认证、channel。

使用 ESP-IDF 组件：

```powershell
cd firmware/ESPSerialSSH
idf.py add-dependency "skuodi/libssh2_esp==1.1.0"
```

然后参考组件示例：

```text
libssh2_esp/examples/ssh2_exec
```

实验：

- 连接 SSH 服务器；
- 校验主机密钥；
- 密码认证；
- 执行 `uptime` 或 `ls`；
- 打印退出码。

验收：

- 能成功执行命令；
- 主机密钥不匹配时能阻断；
- 密码错误时能显示原因。

### L7：交互式 shell + PTY

**目标：** 把“执行命令”升级为“交互式终端”。

关键 API：

```c
libssh2_channel_open_session(session);
libssh2_channel_request_pty_ex(channel, "vt100", 5, NULL, 0, 80, 24, 0, 0);
libssh2_channel_shell(channel);
libssh2_channel_read(channel, buf, len);
libssh2_channel_write(channel, buf, len);
libssh2_channel_request_pty_size(channel, 80, 24);
libssh2_keepalive_config(session, 1, 30);
```

注意：

- 会话设为非阻塞：`libssh2_session_set_blocking(session, 0)`；
- 用 `libssh2_session_block_directions()` + `select()` 等待可读/可写；
- 不要在一个任务里阻塞读 UART 和 SSH；
- 用 FreeRTOS 队列把 UART RX、SSH RX、UART TX 解耦。

验收：

- 在 PC 串口终端上能看到 shell 提示符；
- 输入命令能执行；
- `Ctrl+C` 能中断远程命令；
- 断开后能回到空闲状态。

### L8：VT100 适配层

**目标：** 把 SSH 输出转换为 VT100 可显示的内容。

建议先在 PC 上写纯 C++ 单元测试，再集成到固件：

- UTF-8 解码；
- SGR 解析与降级；
- 256 色/真彩色参数消费；
- OSC/DCS/APC/PM 消费；
- DEC Special Graphics 映射；
- 非法序列/超长序列处理；
- 换行/退格/7 位输出。

验收：

- 颜色命令不出现 `[38;5;...` 文本；
- 中文/emoji 按策略替换；
- 超长序列不会死循环；
- 24 小时运行无内存增长。

### L9：菜单、状态机、诊断

**目标：** 完成产品化功能。

- 独立按键进入菜单；
- 菜单挂起/恢复 SSH 会话；
- 配置校验与保存；
- 主机密钥指纹显示；
- 诊断计数器；
- LED 状态；
- 恢复出厂。

---

## 6. 建议的项目结构

```text
ESPSerialSSH/
├─ firmware/
│  ├─ CMakeLists.txt
│  ├─ sdkconfig.defaults
│  ├─ partitions.csv
│  ├─ main/
│  │  ├─ CMakeLists.txt
│  │  └─ app_main.c
│  └─ components/
│     ├─ app/                 # 状态机、任务编排
│     ├─ config/              # 配置模型、NVS
│     ├─ menu/                # 文本菜单
│     ├─ terminal_uart/       # UART、环形缓冲、流控
│     ├─ wifi_manager/        # Wi-Fi 扫描/连接/重连
│     ├─ ssh_client/          # libssh2 封装
│     ├─ vt100/               # UTF-8/ANSI 适配
│     └─ diagnostics/         # 日志、计数器
├─ tests/                     # PC 端单元测试
└─ docs/
```

依赖配置放在 `main/idf_component.yml`：

```yaml
dependencies:
  skuodi/libssh2_esp:
    version: "==1.1.0"
```

> 建议锁定版本，不要使用 `*`，避免组件更新导致构建漂移。

---

## 7. 关键 `menuconfig` 配置

首版建议关注：

| 配置项 | 建议 |
|---|---|
| Target | ESP32-S3 |
| CPU frequency | 240 MHz |
| Flash size | 根据开发板选择 8 MB / 16 MB |
| PSRAM | 若开发板为 N16R8，选择 OPI PSRAM |
| Partition Table | 自定义，app 分区至少 2–3 MB |
| FreeRTOS tick rate | 1000 Hz（便于超时控制） |
| Log output | Default level Info；调试时改 Debug |
| mbedTLS | 默认即可；若 SSH 稳定性有问题再调 |
| LWIP | 默认即可；高吞吐时再调 TCP 窗口 |
| Wi-Fi | 2.4 GHz STA；关闭省电模式以降低延迟 |
| NVS | 默认分区；后续可启用加密 |

> 不要一开始改太多底层参数。先用默认配置跑通，再根据测量结果调整。

---

## 8. 调试与排错

### 8.1 串口日志

```c
ESP_LOGI(TAG, "Wi-Fi connected, IP: %s", ip);
ESP_LOGW(TAG, "SSH handshake failed: %d", rc);
ESP_LOGE(TAG, "UART RX overflow");
```

查看日志：

```powershell
idf.py -p COM5 monitor
```

### 8.2 查看固件大小

```powershell
idf.py size
idf.py size-components
```

如果 app 分区不够，调整 `partitions.csv` 或选择更大的分区表。

### 8.3 查看内存

```c
heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
```

SSH 会话期间建议保留 ≥ 80 KB 内部 RAM。

### 8.4 常见问题

| 问题 | 可能原因 | 处理 |
|---|---|---|
| `idf.py` 找不到 | 没有加载 ESP-IDF 环境 | 使用 EIM 的 ESP-IDF 终端 |
| 串口打不开 | COM 口被占用/驱动问题 | 关闭其他串口工具；安装 CP210x/CH340 驱动 |
| 烧录失败 | 未进入下载模式/线缆问题 | 按住 BOOT 再按 RESET；换数据线 |
| 编译找不到 libssh2 | 依赖未拉取 | `idf.py reconfigure` 或删除 `build/` 重来 |
| 运行内存不足 | PSRAM 未启用/缓冲太大 | 检查 PSRAM 配置，减小 SSH 窗口 |
| Wi-Fi 连不上 | 2.4 GHz/密码/信号 | 确认 SSID 和密码；查看 RSSI |
| SSH 握手失败 | 算法不兼容 | 打开 libssh2 调试日志，检查服务器算法 |

---

## 9. 第一周建议安排

| 天数 | 任务 | 产出 |
|---|---|---|
| Day 1 | 安装 EIM + ESP-IDF v5.5.6 + VS Code 扩展 | 能编译烧录 `hello_world` |
| Day 2 | GPIO 按键/LED、FreeRTOS 任务 | 按键消抖、LED 状态机 |
| Day 3 | UART1 回环、115200、RTS/CTS | 串口吞吐测试通过 |
| Day 4 | NVS 配置保存、Wi-Fi 扫描/连接 | 能保存 SSID 并联网 |
| Day 5 | TCP 客户端 + libssh2 `ssh2_exec` 示例 | 能远程执行命令 |
| Day 6–7 | 交互式 shell + PTY 原型 | PC 终端可操作远程 shell |

完成以上内容后，再进入正式的项目骨架和 M1 开发。

---

## 10. 参考资源

- ESP-IDF 官方文档（ESP32-S3）：<https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/>
- ESP-IDF Windows 安装：<https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/windows-setup.html>
- ESP-IDF VS Code 扩展：<https://docs.espressif.com/projects/vscode-esp-idf-extension/en/latest/>
- ESP32-S3-DevKitC-1：<https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/index.html>
- libssh2_esp 组件：<https://github.com/skuodi/libssh2_esp>
- libssh2 官方文档：<https://libssh2.org/docs.html>
- PocketSSH（基于 libssh2_esp 的便携 SSH 终端，可参考）：<https://github.com/0015/PocketSSH>

---

## 11. 下一步

建议按以下顺序推进：

1. 安装 ESP-IDF v5.5.6，跑通 `hello_world`；
2. 确认开发板型号、Flash/PSRAM 容量和 COM 口；
3. 建立 `firmware/` 项目骨架；
4. 先做 UART1 回环 + Wi-Fi + TCP 三个小实验；
5. 再接入 libssh2，做 `ssh2_exec`；
6. 最后实现交互式 shell 和 VT100 适配层。

如果你愿意，下一步我可以直接帮你：

- 生成 `firmware/` 的 ESP-IDF 项目骨架；
- 写好 `sdkconfig.defaults` 和分区表；
- 创建一个 UART1 回环 + 日志的入门示例；
- 或者从 `hello_world` 开始，一步一步带你操作。

---

## 12. 变更记录

| 版本 | 日期 | 说明 |
|---|---|---|
| v0.1 | 2026-11-02 | 初稿：ESP-IDF 选型、Windows 安装、学习路径与项目结构 |
