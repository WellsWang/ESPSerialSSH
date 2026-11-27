# ESPSerialSSH 开发计划

| 项目 | 内容 |
|---|---|
| 项目名称 | ESPSerialSSH |
| 文档版本 | v1.5 |
| 文档日期 | 2026-11-04 |
| 文档状态 | 基线已确认 |
| 文档类型 | 开发计划（分阶段实施） |
| 技术基线 | ESP-IDF v5.5.6、ESP32-S3-DevKitC-1 N16R8、Liberty Freedom 100（DB25，9600 8N1）、`skuodi/libssh2_esp` 1.1.0 |
| 关联文档 | `docs/requirements.md`、`docs/test-plan.md`、`docs/esp-idf-getting-started.md`、`docs/development-framework-plan.md` |
| 配套测试文档 | `docs/test-plan.md`（测试用例、环境、追溯矩阵、验收映射） |

---

## 1. 目的与范围

### 1.1 目的

本文档把 `docs/requirements.md` 中的需求拆分为可独立开发、可逐步验证、可分阶段交付的任务，回答：

1. **做什么**：模块如何划分，每个阶段实现哪些功能；
2. **按什么顺序做**：阶段依赖、关键路径、可并行工作；
3. **做到什么程度算完成**：每阶段交付物和退出标准；
4. **怎么证明做对了**：每阶段对应的测试用例编号，详细用例见 `docs/test-plan.md`。

### 1.2 范围

| 包含 | 不包含 |
|---|---|
| ESP32-S3 固件（UART、Wi-Fi、SSH、菜单、VT100 适配、诊断） | 自定义 PCB 设计、外壳、量产认证 |
| RS-232 接口模块选型与接线 | OTA、私钥认证、SCP/SFTP、多会话 |
| 局域网 Ubuntu Server 26.04 LTS 测试环境 | Web/手机 App/蓝牙配置 |
| PC 端单元测试、CI、发布包 | 中文菜单、完整 VT100 屏幕仿真 |

### 1.3 文档使用方式

- 阶段开始前：确认前置条件、任务清单、测试环境；
- 开发过程中：任务编号与提交信息关联，测试用例与代码同步提交；
- 阶段结束前：执行本阶段测试 + 之前阶段 P0 回归；
- 阶段评审：对照“退出标准”给出通过 / 有条件通过 / 退回；
- 每阶段完成后：回填实际工时、测试结果和风险变化。

---

## 2. 已确认的项目基线

### 2.1 硬件基线

| 项目 | 确认值 | 说明 |
|---|---|---|
| 开发板 | **ESP32-S3-DevKitC-1 N16R8** | 官方开发板 |
| Flash | 16 MB | 足够 4 MB app + NVS + 预留 |
| PSRAM | 8 MB Octal（OPI） | 用于 SSH 缓冲、日志、大块数据 |
| 终端 | **Liberty Freedom 100**（VT100 兼容），DB25，9600 8N1，80×24，无流控 | 开发期先用 Tera Term 模拟，P10 实机验收 |
| RS-232 | MAX3232 类 3.3 V 模块 + DB25 转 DB9 适配 | 设备按 DCE 设计 |
| 调试/烧录 | USB Serial/JTAG（GPIO19/20） | 不占用终端 UART |
| 供电 | USB 5 V | 典型 ≤ 250 mA，峰值 ≤ 500 mA |
| 配置按键 | GPIO4，按下接地，内部上拉 | 短按进菜单，长按恢复出厂 |
| 状态灯 | GPIO48 板载 WS2812 | 按实际板型确认 |

**N16R8 引脚注意事项：**

- Octal PSRAM 占用 **GPIO33–GPIO37**，这些引脚不得用于 UART/按键/LED；
- 避免 Strapping 引脚 **GPIO0/3/45/46**；
- **GPIO19/20** 为原生 USB，保留给调试；
- 需求文档建议的 UART1（GPIO17/18）、RTS/CTS（GPIO5/6）、DSR/DCD（GPIO7/15）、按键（GPIO4）、LED（GPIO48）均不与上述冲突。
- Liberty Freedom 100 是否要求 DSR/DCD 有效尚未确认：GPIO7/15 先预留，P10 实机验证；若不需要则不焊接/不驱动。

### 2.2 网络与服务器基线

| 项目 | 确认值 | 说明 |
|---|---|---|
| Wi-Fi | 2.4 GHz，WPA2-PSK | WPA3 作为 P1 验证项 |
| SSH 服务器 | **局域网内 Ubuntu Server 26.04 LTS** | OpenSSH，密码认证，仅现代算法 |
| 测试账号 | `sshtest`（示例） | 普通用户，可登录 shell |
| 服务器地址 | 局域网 IPv4，例如 `192.168.1.50:22` | 测试时记录实际值 |
| 故障模拟 | 关闭/重启 `sshd`、防火墙阻断、AP 断开 | 用于重连与恢复测试 |
| 主机密钥轮换 | 备份并重建 `/etc/ssh/ssh_host_*` | 用于 TOFU 不匹配测试 |
| 旧算法兼容 | 不需要 | Ubuntu 26.04 默认现代算法；不实现兼容模式 |

> 不使用 WSL/Docker 作为主测试服务器，避免虚拟网络引入额外变量；如无独立 Ubuntu 主机，可用局域网内任意 Linux 设备或树莓派替代。

### 2.3 软件基线

| 项目 | 版本 | 说明 |
|---|---|---|
| ESP-IDF | **v5.5.6** | 通过 EIM 安装，锁定版本 |
| SSH 组件 | `skuodi/libssh2_esp` **1.1.0** | libssh2 1.11.1，BSD-3 |
| 构建工具 | CMake + Ninja（随 ESP-IDF） | 不依赖系统 Python |
| 编辑器 | VS Code + ESP-IDF 扩展 | 使用 EIM 管理的工具链 |
| 版本控制 | Git | 当前目录尚未初始化仓库，P0 完成 |

### 2.4 测试顺序基线

本项目明确采用“**先模拟、后实机**”的验证顺序：

```text
① PC 单元测试（纯逻辑）
        ↓
② 开发板组件测试（USB Serial/JTAG 看日志）
        ↓
③ Tera Term + USB-RS232 + MAX3232（模拟 VT100，覆盖 9600～115200）
        ↓
④ Liberty Freedom 100 实机 9600 8N1（P10 最终验收）
```

原因：

- 早期用 Tera Term 可以快速定位是固件问题还是终端/线序问题；
- Tera Term 支持 115200、7E1、132 列等组合，便于覆盖需求中的串口参数矩阵；
- Liberty Freedom 100 固定 9600 8N1，放到 P10 做最终兼容性和显示验收，避免早期被硬件差异阻塞。

### 2.5 关键假设

| 编号 | 假设 |
|---|---|
| A-01 | 终端为 **Liberty Freedom 100**（VT100 兼容），**9600 8N1，80×24，无流控** |
| A-02 | 终端使用 **DB25** 接口，角色为 DTE；设备按 DCE 设计，使用 DB25 转 DB9 适配 |
| A-03 | 至少支持 TXD/RXD/GND 三线；DSR/DCD 是否必需暂未知，硬件预留 |
| A-04 | 局域网 **Ubuntu Server 26.04 LTS + OpenSSH** 可通过 Wi-Fi 访问，允许密码认证 |
| A-05 | 同一时间只服务一个终端、一个 SSH 会话 |
| A-06 | 首版不要求 OTA、私钥认证、SCP/SFTP、多会话、旧算法兼容、Flash/NVS 加密 |
| A-07 | 开发板为 N16R8，PSRAM 可用；若实际为其他型号，需调整分区和缓冲预算 |

### 2.6 非目标

- 完整 VT100/VT220 终端仿真器（不维护屏幕缓冲区）；
- 中文/CJK 显示与输入法；
- SSH 私钥/证书认证、端口转发、X11；
- 多 SSH 会话、多终端；
- Web/手机 App/蓝牙配置；
- OTA 升级；
- 旧版 SSH 算法兼容模式（目标服务器为 Ubuntu Server 26.04 LTS）；
- Flash 加密 / NVS 加密（本期不启用，文档说明物理访问风险）；
- 自定义 PCB、外壳量产、EMC/安规认证。

---

## 3. 开发策略

### 3.1 垂直切片

每个阶段交付一个“端到端可观察”的切片，而不是孤立模块：

| 阶段 | 可观察结果 |
|---|---|
| P1 | PC 串口终端能双向收发 |
| P2 | 配置能保存，断电后仍在 |
| P3 | 能通过菜单完成全部配置 |
| P4 | 菜单能扫描、连接 Wi-Fi 并显示 IP |
| P5 | 现代终端输出经适配后不出现乱码/参数文本 |
| P6 | 能密码登录并执行远程命令 |
| P7 | Tera Term 能操作远程 shell |
| P8 | 上电自动连接，按键可挂起会话进菜单 |
| P9 | 诊断页、恢复出厂、看门狗可用 |
| P10 | Liberty Freedom 100 端到端可用，24h 稳定 |

### 3.2 测试左移

- VT100 解析、UTF-8 解码、配置校验、菜单输入解析先在 PC 上做单元测试；
- SSH 协议相关逻辑尽量与 FreeRTOS/socket 解耦，便于用本机回环测试；
- 每个 bug 修复必须补充对应测试用例。

### 3.3 每阶段 Definition of Done

1. 代码合并到主分支；
2. 本阶段测试用例全部执行，P0 用例 100% 通过；
3. 之前阶段 P0 回归通过；
4. 无 S1/S2 未解决缺陷；
5. 交付物齐全（代码、测试、文档、配置）；
6. 阶段评审通过。

### 3.4 分支与 CI

```text
main
 ├─ feature/p0-skeleton
 ├─ feature/p1-uart
 ├─ feature/p2-config
 ├─ feature/p5-vt100
 └─ ...
```

每个 PR 至少执行：

- `idf.py build`（esp32s3）；
- PC 端单元测试；
- `idf.py size` 大小检查；
- `clang-format` 格式检查；
- 可选 `clang-tidy`。

CI 产物：固件 `.bin`、`.map`、size 报告、单元测试报告、构建日志。

### 3.5 代码约定

- 使用 ESP-IDF C 风格；VT100 适配层用纯 C，可在 PC 编译；
- 热路径避免动态分配和无限增长的字符串；
- 所有缓冲区有明确上限；
- 所有错误路径有日志和计数器；
- 密码、密钥不进入日志；
- 任务栈、队列长度、缓冲区大小集中配置；
- 组件之间只通过头文件接口和 FreeRTOS 队列/事件通信。

---

## 4. 架构与模块分解

### 4.1 架构图

```text
+----------------+      RS-232       +---------------------------+      Wi-Fi       +------------------+
| Liberty F100   |<------------------>| ESP32-S3 N16R8            |<---------------->| Ubuntu 26.04      |
| 终端（DTE）     |  TX/RX/GND         |                           |  802.11 b/g/n     | OpenSSH 服务器    |
+----------------+                    |  +---------------------+  |                   +------------------+
                                      |  | terminal_uart       |  |
                                      |  |  - UART1            |  |
                                      |  |  - 环形缓冲/流控     |  |
                                      |  +----------+----------+  |
                                      |             |             |
                                      |  +----------v----------+  |
                                      |  | vt100 translator    |  |
                                      |  |  - UTF-8/ANSI       |  |
                                      |  +----------+----------+  |
                                      |             |             |
                                      |  +----------v----------+  |
                                      |  | session manager     |  |
                                      |  |  - 状态机/队列       |  |
                                      |  +----+-----------+----+  |
                                      |       |           |       |
                                      |  +----v----+  +---v----+  |
                                      |  | menu    |  | ssh    |  |
                                      |  | config  |  | client |  |
                                      |  +---------+  +--------+  |
                                      |                           |
                                      |  button / LED / diagnostics|
                                      +---------------------------+
```

### 4.2 模块职责

| 模块 | 职责 | 主要需求 |
|---|---|---|
| `app_core` | 启动流程、状态机、任务编排、事件分发 | FR-01、FR-12 |
| `board` | 按键消抖、短按/长按、LED 状态 | FR-09 |
| `terminal_uart` | UART1 初始化、环形缓冲、RTS/CTS、XON/XOFF、错误计数 | FR-03、FR-07 |
| `config` | 配置模型、默认值、校验、NVS 读写、迁移、恢复出厂 | FR-05 |
| `menu` | 文本菜单、输入编辑、密码掩码、保存/放弃、超时 | FR-04 |
| `wifi_manager` | 扫描、连接、DHCP/静态 IP、重连、状态 | FR-02 |
| `ssh_client` | TCP、握手、主机密钥、密码认证、PTY、channel、保活 | FR-06 |
| `vt100` | UTF-8 解码、ANSI/DEC 解析、SGR 降级、字符集转换、换行/退格 | FR-08 |
| `diagnostics` | 日志环形缓冲、计数器、堆/PSRAM/网络/会话状态 | FR-10 |
| `test_support` | PC 单元测试、串口吞吐脚本、测试数据 | 全部 |

### 4.3 任务与数据流

| 任务 | 优先级 | 职责 |
|---|---|---|
| `uart_rx_task` | 高 | 读取 UART RX，写入输入队列；处理 XON/XOFF |
| `ssh_rx_task` | 高 | 非阻塞读 SSH，送入 VT100 适配层，再写入 UART TX 队列 |
| `ssh_tx_task` | 中 | 从输入队列取数据，写入 SSH channel |
| `uart_tx_task` | 中 | 从输出队列取数据，写 UART TX |
| `app_task` | 中 | 状态机、自动连接、重连、菜单挂起/恢复 |
| `menu_task` | 中 | 菜单渲染和输入处理 |
| `button_led_task` | 低 | 按键扫描、LED 状态 |
| `diag_task` | 低 | 周期采集堆、Wi-Fi、会话状态 |

```text
UART RX -> uart_rx_task -> input_queue -> ssh_tx_task -> SSH channel
SSH channel -> ssh_rx_task -> vt100_feed() -> output_queue -> uart_tx_task -> UART TX
```

### 4.4 关键接口边界

| 接口 | 作用 |
|---|---|
| `terminal_read(buf, len, timeout)` | 统一读取终端字节，菜单和 SSH 共用 |
| `terminal_write(buf, len)` | 统一写终端字节 |
| `ssh_connect(cfg)` / `ssh_open_shell(cols, rows)` | SSH 连接与交互式会话 |
| `ssh_read(buf, len)` / `ssh_write(buf, len)` | 非阻塞通道读写 |
| `config_load()` / `config_save()` / `config_reset()` | 配置生命周期 |
| `vt100_feed(input, len, output_cb, user)` | 流式适配，输出回调 |
| `menu_open()` / `menu_feed_byte()` / `menu_close()` | 菜单生命周期 |
| `app_event_post(event)` | 按键、Wi-Fi、SSH、错误事件 |

### 4.5 目录结构

```text
ESPSerialSSH/
├─ firmware/
│  ├─ CMakeLists.txt
│  ├─ sdkconfig.defaults
│  ├─ partitions.csv
│  ├─ main/
│  │  ├─ CMakeLists.txt
│  │  ├─ idf_component.yml
│  │  └─ app_main.c
│  └─ components/
│     ├─ app_core/
│     ├─ board/
│     ├─ config/
│     ├─ menu/
│     ├─ terminal_uart/
│     ├─ wifi_manager/
│     ├─ ssh_client/
│     ├─ vt100/
│     └─ diagnostics/
├─ tests/
│  ├─ host/
│  │  ├─ CMakeLists.txt
│  │  ├─ test_vt100.c
│  │  ├─ test_utf8.c
│  │  └─ test_config.c
│  └─ scripts/
│     ├─ serial_throughput.py
│     ├─ ansi_corpus.py
│     └─ power_cycle.py
└─ docs/
```

### 4.6 资源预算（N16R8）

| 资源 | 预算 | 说明 |
|---|---|---|
| App 分区 | 4 MB | libssh2 + mbedTLS + 应用，预留增长 |
| NVS | 64 KB | 配置 + 主机密钥指纹 + 计数 |
| 内部 RAM 空闲 | 会话期间 ≥ 80 KB | 避免 SSH/mbedTLS 分配失败 |
| PSRAM | 8 MB 可用 | 大缓冲、日志、SSH 窗口 |
| UART RX/TX | 各 4 KB | 可调 |
| SSH 输出缓冲 | ≥ 8 KB | 菜单挂起时使用 |
| VT100 序列缓冲 | ≤ 512 B/序列 | 固定上限 |
| 日志环形缓冲 | 32 条 | 固定内存 |

> 分区建议（16 MB）：`nvs 64K`、`phy_init 4K`、`factory 4M`、`storage 1M`，其余预留。

---

## 5. 分阶段计划

### 阶段总览

| 阶段 | 名称 | 核心目标 | 依赖 | 参考工作量 |
|---|---|---|---|---|
| P0 | 工程环境与骨架 | 能编译、烧录、跑通 hello world | 无 | 1–2 天 |
| P1 | 硬件 bring-up 与 UART | PC 终端可双向收发 | P0 | 2–3 天 |
| P2 | 配置模型与 NVS | 配置可保存、校验、恢复 | P1 | 2–3 天 |
| P3 | 文本菜单框架 | 能通过菜单编辑并保存配置 | P2 | 3–5 天 |
| P4 | Wi-Fi 管理 | 能扫描、连接、显示 IP | P1 | 2–3 天 |
| P5 | VT100 适配层 | 服务器输出能转成 VT100 安全流 | P0 | 4–6 天 |
| P6 | SSH 基础通道 | 密码认证 + 执行远程命令 | P4 | 3–5 天 |
| P7 | 交互式会话 | Tera Term 可操作远程 shell | P5、P6 | 5–8 天 |
| P8 | 会话管理、按键与 LED | 自动连接、菜单挂起/恢复、状态灯 | P3、P4、P7 | 4–6 天 |
| P9 | 诊断、安全与恢复 | 可观测、可恢复、安全默认 | P8 | 3–5 天 |
| P10 | 系统集成与稳定性 | Liberty Freedom 100 端到端、24h soak | P9 | 5–10 天 |
| P11 | 发布准备 | 文档、版本、可复现构建 | P10 | 2–3 天 |

> 工作量为单人参考值，不含硬件采购、等待和返工。建议预留 20%–30% 缓冲。

### 5.1 阶段依赖

```text
P0
 └─> P1
      ├─> P2 ─> P3 ─┐
      ├─> P4 ─> P6 ─┤
      └─> P5 ───────┤
                     v
                    P7
                     v
                    P8
                     v
                    P9
                     v
                    P10
                     v
                    P11
```

- P5（VT100）只依赖 P0，可与 P2/P3/P4 并行；
- P6（SSH）依赖 P4；
- P7 依赖 P5 和 P6；
- P8 依赖 P3、P4、P7；
- P9/P10 依赖前面所有阶段。

### 5.2 与需求里程碑的映射

| 需求里程碑 | 对应阶段 | 说明 |
|---|---|---|
| M1 原型验证 | P0–P7 | 打通 UART ↔ Wi-Fi ↔ SSH，Tera Term 可登录 |
| M2 菜单与配置 | P2–P4、P8 | 可通过终端完成配置并自动连接 |
| M3 VT100 适配 | P5、P7、P10 | Liberty Freedom 100 上稳定使用 shell/全屏程序 |
| M4 稳定性 | P9–P11 | 24h soak、兼容性测试、发布候选 |

---

### P0 工程环境与骨架

**目标：** 建立可编译、可烧录、可回归的 ESP-IDF 工程，确认 N16R8 工具链和开发板正常。

**前置条件：**

- 已安装 ESP-IDF v5.5.6（EIM）；
- VS Code ESP-IDF 扩展可用；
- ESP32-S3-DevKitC-1 N16R8、USB 数据线；
- Git 可用。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P0-01 | 安装/验证 ESP-IDF v5.5.6 | `idf.py --version` 输出正确 |
| P0-02 | 初始化 Git 仓库，建立 `.gitignore` | 仓库基础 |
| P0-03 | 创建 `firmware/` 工程骨架 | CMake、main、components |
| P0-04 | 配置目标 esp32s3、16 MB Flash、Octal PSRAM | `sdkconfig.defaults` |
| P0-05 | 建立分区表（app 4 MB、NVS 64 KB） | `partitions.csv` |
| P0-06 | 加入 `skuodi/libssh2_esp==1.1.0` 依赖 | `idf_component.yml` |
| P0-07 | 建立 PC 单元测试骨架 | `tests/host/CMakeLists.txt` |
| P0-08 | 建立 CI（build + host tests + size） | `.github/workflows/ci.yml` |
| P0-09 | 编写 README、`.clang-format` | 仓库基础文件 |

**交付物：** 可编译烧录的工程、分区表、依赖锁定、CI 配置、size 基线。

**退出标准：**

- 开发板能烧录并看到启动日志；
- `idf.py size` 基线记录完成，app 分区未溢出；
- PSRAM 被正确识别（启动日志显示 8 MB）；
- 工程骨架、分区表、依赖、CI 就绪；
- 无阻塞性环境问题。

**对应测试：** `P0-T01` ～ `P0-T10`（见 `docs/test-plan.md` 6.1）。

**风险：**

- 系统 Python 3.14 与工具链冲突：使用 EIM 管理的 Python；
- 路径含空格/中文：ESP-IDF 安装路径保持短路径；
- 开发板 USB 口/驱动问题：确认 COM 口和 CP210x/CH340 驱动。

---

### P1 硬件 bring-up 与 UART

**目标：** 打通 ESP32-S3 UART1 ↔ MAX3232 ↔ RS-232 ↔ Tera Term，验证按键和 LED，建立后续所有串口测试的基础。

**前置条件：**

- P0 完成；
- MAX3232 3.3 V 模块、DB9/DB25 连接器、USB-RS232 适配器；
- Tera Term；
- 万用表（建议）、示波器/逻辑分析仪（可选）；
- 开发板原理图/引脚定义。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P1-01 | 按引脚表连接 UART1/按键/LED | 接线图 |
| P1-02 | 实现 UART1 初始化（默认 9600 8N1） | `terminal_uart` 初版 |
| P1-03 | 实现 RX/TX 环形缓冲 | 缓冲模块 |
| P1-04 | 实现 UART 回环测试模式 | 测试固件 |
| P1-05 | 支持 9600/19200/38400/57600/115200 | 波特率配置 |
| P1-06 | 支持 7/8 数据位、None/Even/Odd、1/2 停止位 | UART 配置 |
| P1-07 | 无流控基线；预留 RTS/CTS、XON/XOFF（P2 可选） | 流控（本期不启用） |
| P1-08 | 实现按键消抖和短按/长按识别 | `board/button` |
| P1-09 | 实现 LED 状态 | `board/led` |
| P1-10 | 记录 UART 溢出/错误计数 | 诊断计数器 |

**交付物：** UART 驱动、环形缓冲、回环固件、接线说明、吞吐测试脚本初版。

**退出标准：**

- Tera Term 可稳定双向收发；
- 9600 与 115200 均通过回环测试；
- 按键/LED 可用；
- RS-232 电平/线序确认；
- 无流控下的反压/溢出路径有测试记录。

**对应测试：** `P1-T01` ～ `P1-T16`。

**风险：**

- MAX3232 模块通道数不足：三线先跑通，完整信号换 MAX3243 类模块；
- DTE/DCE 线序错误：用 breakout 逐根测量；
- 电平损坏风险：禁止 RS-232 直接接 ESP32；
- 地环路：不同电源时使用隔离模块。

---

### P2 配置模型与 NVS

**目标：** 建立统一配置模型，支持默认值、校验、保存、加载、迁移、恢复出厂和敏感信息保护。

**前置条件：** P1 完成；NVS 分区可用。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P2-01 | 定义配置结构体（Network/SSH/Serial/System） | `config.h` |
| P2-02 | 定义默认值和范围 | `config_defaults.c` |
| P2-03 | 实现字段校验（IP、端口、SSID、密码长度等） | `config_validate()` |
| P2-04 | 实现 NVS 加载/保存 | `config_load/save()` |
| P2-05 | 实现双槽 + 序号 + CRC 的原子保存 | 掉电保护 |
| P2-06 | 实现 schema 版本和迁移 | `config_migrate()` |
| P2-07 | 实现恢复出厂 | `config_reset()` |
| P2-08 | 实现密码/密钥脱敏 | 日志过滤 |
| P2-09 | 编写 PC 单元测试 | `test_config.c` |

**交付物：** 配置模块、默认配置、校验规则、NVS 读写、单元测试。

**退出标准：**

- 配置可可靠保存/加载；
- 掉电和损坏可恢复；
- 密码不泄露；
- 单元测试通过。

**对应测试：** `P2-T01` ～ `P2-T10`。

**风险：**

- NVS 写放大/寿命：仅在配置变更时写；
- 双槽实现复杂：先单槽 + CRC，再升级双槽；
- 迁移逻辑遗漏：保留旧 schema 测试样本。

---

### P3 文本菜单框架

**目标：** 实现可在 80×24 VT100 上运行的 ASCII 文本菜单，完成参数编辑、校验、保存/放弃和超时。

**前置条件：** P2 完成；P1 串口通路可用。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P3-01 | 菜单渲染引擎（清屏、光标、反显） | `menu_render` |
| P3-02 | 菜单状态机（主菜单/子页/编辑/确认） | `menu_fsm` |
| P3-03 | 输入解析（数字、Enter、Esc、Backspace、方向键） | `menu_input` |
| P3-04 | 密码输入掩码 | 密码字段 |
| P3-05 | 参数校验和错误提示 | 校验回调 |
| P3-06 | 保存/放弃/确认对话框 | 保存流程 |
| P3-07 | 菜单空闲超时 | 超时退出 |
| P3-08 | 主菜单和 Network/SSH/Serial/System/Diagnostics 页面 | 页面骨架 |
| P3-09 | 按键进入/退出菜单 | 与 board 集成 |
| P3-10 | 菜单渲染的 PC 单元测试 | 黄金输出 |

**交付物：** 菜单引擎、页面骨架、输入解析、渲染测试。

**退出标准：**

- 可通过菜单完成全部配置；
- 密码掩码、校验、保存/放弃、超时可用；
- 菜单在 80×24 下完整显示；
- 菜单不阻塞串口数据通路（P8 验证）。

**对应测试：** `P3-T01` ～ `P3-T12`。

**风险：**

- 终端方向键序列差异：同时支持数字键，避免依赖方向键；
- 全屏重绘闪烁：先接受，后续优化局部刷新；
- 菜单与 SSH 共用 UART：P8 统一做会话挂起。

---

### P4 Wi-Fi 管理

**目标：** 实现 2.4 GHz STA 扫描、连接、DHCP/静态 IP、断线重连和状态显示。

**前置条件：** P1 完成；2.4 GHz 路由器/热点；测试 SSID/密码。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P4-01 | 初始化 `esp_netif`/`esp_event`/`esp_wifi` | Wi-Fi 基础 |
| P4-02 | 实现扫描并返回 SSID/RSSI/加密方式 | `wifi_scan()` |
| P4-03 | 实现 WPA2/WPA3 连接 | `wifi_connect()` |
| P4-04 | 实现 DHCP 和静态 IP | 网络配置 |
| P4-05 | 实现主机名 | `esp_netif_set_hostname` |
| P4-06 | 实现断线重连退避（5/10/30/60 秒） | 重连策略 |
| P4-07 | 实现状态查询（IP/网关/DNS/RSSI） | `wifi_status()` |
| P4-08 | 会话期间关闭省电模式 | `esp_wifi_set_ps(WIFI_PS_NONE)` |
| P4-09 | 菜单/诊断页显示状态 | UI 集成 |
| P4-10 | 错误原因映射 | 认证失败/找不到 AP/超时 |

**交付物：** Wi-Fi 管理模块、扫描/连接/重连、状态查询。

**退出标准：**

- 能扫描、连接、获取 IP；
- 断线可恢复；
- 状态显示正确；
- 错误路径有明确提示。

**对应测试：** `P4-T01` ～ `P4-T12`。

**风险：**

- 2.4 GHz 干扰：测试多个信道/距离；
- WPA3 兼容性：以 WPA2 为基线，WPA3 作为 P1；
- 静态 IP 配置错误导致失联：菜单保留恢复方式。

---

### P5 VT100 适配层

**目标：** 实现纯 C、流式、内存有上限的 VT100 适配层，把 SSH 服务器输出转换为 VT100 可安全显示的 7 位字符流。

**前置条件：** P0 完成；可在 PC 上编译/运行单元测试；准备 ANSI/UTF-8 测试语料。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P5-01 | 定义流式 API 和输出回调 | `vt100.h` |
| P5-02 | UTF-8 解码器（1–4 字节、非法序列） | `utf8.c` |
| P5-03 | ANSI/DEC 解析状态机（ESC/CSI/OSC/DCS/APC/PM） | `ansi_parser.c` |
| P5-04 | SGR 解析与属性降级 | `sgr.c` |
| P5-05 | 颜色序列完整消费（含 256/真彩色） | `sgr.c` |
| P5-06 | DEC Special Graphics 映射 | `dec_graphics.c` |
| P5-07 | 拉丁字母去重音/非 ASCII 降级 | `charset.c` |
| P5-08 | 换行/退格/7 位输出 | `output.c` |
| P5-09 | 序列长度上限/超限丢弃/计数 | `limits.c` |
| P5-10 | 黄金用例 + fuzz 测试 | `tests/host/test_vt100.c` |
| P5-11 | 性能测试（115200 等效吞吐） | `tests/host/bench_vt100.c` |

**交付物：** 纯 C 适配库、单元测试、黄金语料、性能数据。

**退出标准：**

- 所有 P0 用例通过；
- fuzz 无崩溃、无越界、无死循环；
- 输出严格 7 位；
- 黄金用例覆盖常见现代终端输出；
- 性能满足 115200 串口吞吐。

**对应测试：** `P5-T01` ～ `P5-T21`。

**风险：**

- 现代终端序列太多：以“安全消费 + 必要映射”为原则；
- 宽字符列宽：文档说明限制，不做屏幕缓冲；
- 备用屏幕：默认消费，可选清屏，明确不恢复原屏幕。

---

### P6 SSH 基础通道

**目标：** 完成 TCP 连接、SSH 握手、主机密钥校验、密码认证和远程命令执行。

**前置条件：**

- P4 完成（Wi-Fi 可用）；
- 局域网 Ubuntu Server 26.04 LTS 已安装并启动 OpenSSH；
- 测试账号 `sshtest` 可密码登录；
- `skuodi/libssh2_esp` 依赖已加入。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P6-01 | 封装 libssh2 初始化/清理 | `ssh_client` 初版 |
| P6-02 | TCP 连接、DNS 解析、超时 | `ssh_socket` |
| P6-03 | 非阻塞握手 + `select` 等待 | `ssh_handshake` |
| P6-04 | 获取/校验主机密钥 SHA256 指纹 | TOFU 存储 |
| P6-05 | 密码认证（含 keyboard-interactive） | `ssh_auth` |
| P6-06 | 打开 channel 并执行命令 | `ssh_exec` |
| P6-07 | 错误码映射和日志 | `ssh_error` |
| P6-08 | 保活配置 | `ssh_keepalive` |
| P6-09 | 不实现旧算法兼容模式；仅验证现代算法集合 | 无（目标 Ubuntu Server 26.04 LTS） |
| P6-10 | 测试服务器和测试用例 | `tests/ssh/` |

**交付物：** SSH 封装、主机密钥 TOFU、密码认证、远程命令执行。

**退出标准：**

- 能完成密码认证并执行远程命令；
- 主机密钥 TOFU/不匹配阻断可用；
- 超时/错误路径清晰；
- 连续 50 次连接/断开无内存泄漏。

**对应测试：** `P6-T01` ～ `P6-T15`。

**风险：**

- libssh2_esp 与 ESP-IDF v5.5.6/mbedTLS 兼容性：P6 第一任务就是编译并跑通示例；
- 算法不匹配：记录服务器算法，确认 libssh2 与 Ubuntu 26.04 OpenSSH 的现代算法交集；本期不启用兼容模式；
- 内存不足：减小窗口/缓冲，启用 PSRAM。

---

### P7 交互式会话

**目标：** 通过 PTY 和 channel 双向转发，使 Tera Term 串口终端可以操作远程 shell。

**前置条件：** P5、P6 完成；Tera Term 可模拟 VT100；服务器允许 PTY/shell。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P7-01 | 申请 PTY：`TERM=vt100`、80×24 | `ssh_open_shell()` |
| P7-02 | 打开 shell channel | `ssh_shell` |
| P7-03 | 非阻塞读写 + `select` | `ssh_io` |
| P7-04 | UART RX → SSH 写 | 输入通路 |
| P7-05 | SSH 读 → VT100 → UART TX | 输出通路 |
| P7-06 | 通道窗口/包长度处理 | 流控 |
| P7-07 | 断线/EOF/错误处理 | 会话结束 |
| P7-08 | 终端尺寸变更（80/132） | 配置 |
| P7-09 | 保活与空闲处理 | 稳定性 |
| P7-10 | 端到端测试脚本 | `tests/integration/` |

**交付物：** 交互式 shell、双向转发、PTY 尺寸协商、断线处理。

**退出标准：**

- Tera Term 可完整操作远程 shell；
- 输入/输出/中断/断线/重连可用；
- 流控不丢数据；
- 与 VT100 适配层集成正常。

**对应测试：** `P7-T01` ～ `P7-T16`。

**风险：**

- 非阻塞状态机复杂：先用 `select` + 单任务，再拆多任务；
- PTY 尺寸/TERM 不匹配：抓服务器 `sshd` 日志确认；
- 全屏程序残留：文档说明，不作为 P0 阻塞。

---

### P8 会话管理、按键与 LED

**目标：** 把 UART、Wi-Fi、SSH、菜单、按键、LED 组织成完整状态机，实现自动连接、重试、菜单挂起/恢复和状态指示。

**前置条件：** P3、P4、P7 完成。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P8-01 | 实现应用状态机（INIT/IDLE/WIFI/SSH/SESSION/ERROR/MENU） | `app_core` |
| P8-02 | 启动自动连接流程 | 启动逻辑 |
| P8-03 | 配置不完整进入菜单 | 启动校验 |
| P8-04 | 重试策略（Wi-Fi/SSH） | 退避 |
| P8-05 | 认证失败不自动重试 | 错误策略 |
| P8-06 | 按键短按/长按/上电按住 | 按键集成 |
| P8-07 | 会话中进菜单：暂停转发、保持连接 | 挂起/恢复 |
| P8-08 | 8 KB 输出缓冲 + 反压 | 会话挂起 |
| P8-09 | 菜单超时自动恢复 | 超时 |
| P8-10 | LED 状态机 | 状态灯 |
| P8-11 | 重复连接请求处理 | 单会话 |
| P8-12 | 状态机单元测试 | `test_app_fsm.c` |

**交付物：** 应用状态机、自动连接、菜单挂起/恢复、按键/LED。

**退出标准：**

- 上电自动连接可用；
- 菜单挂起/恢复不丢数据；
- 按键/LED 符合需求；
- 状态机无死锁/非法状态。

**对应测试：** `P8-T01` ～ `P8-T14`。

**风险：**

- 菜单与 SSH 共用 UART：明确“菜单优先、会话挂起”；
- 挂起缓冲溢出：反压 + 超时；
- 状态机复杂：表格驱动 + 单元测试。

---

### P9 诊断、安全与恢复

**目标：** 让设备可观测、可恢复、默认安全。

**前置条件：** P8 完成。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P9-01 | 诊断页：IP/RSSI/SSH 状态/uptime/heap/PSRAM | `diagnostics` |
| P9-02 | 计数器：重连、UART 溢出、UTF-8 替换、未知序列 | 计数器 |
| P9-03 | 最近 32 条日志环形缓冲 | 日志页 |
| P9-04 | 日志级别配置 | `system.log_level` |
| P9-05 | 密码/密钥脱敏审计 | 安全测试 |
| P9-06 | 主机密钥指纹显示/更新 | 菜单 |
| P9-07 | 恢复出厂清除密钥 | 安全 |
| P9-08 | 串口救援模式（轮换波特率） | 恢复 |
| P9-09 | 看门狗 + 重启原因 | 稳定性 |
| P9-10 | 配置损坏恢复流程 | 恢复 |
| P9-11 | 不实现 Flash/NVS 加密；在文档中说明物理访问风险 | 文档说明 |

**交付物：** 诊断页、计数器、日志页、救援模式、看门狗。

**退出标准：**

- 诊断信息可读；
- 安全默认满足；
- 救援/看门狗/配置损坏恢复可用；
- 无敏感信息泄露。

**对应测试：** `P9-T01` ～ `P9-T11`。

**风险：**

- 未启用 Flash/NVS 加密：在用户手册中明确物理访问风险和适用场景；
- 救援模式与正常启动冲突：上电按键优先级明确；
- 日志缓冲占用内存：固定 32 条，环形覆盖。

---

### P10 系统集成与稳定性

**目标：** 在 **Liberty Freedom 100**（DB25，9600 8N1，80×24）+ RS-232 + Wi-Fi + 局域网 **Ubuntu Server 26.04 LTS** 环境完成端到端验证，执行 24 小时 soak 和全部验收用例。

**前置条件：**

- P9 完成；
- Liberty Freedom 100 终端（DB25，9600 8N1，80×24，无流控）；
- 15 米 RS-232 线（可选）；
- 可控 Wi-Fi 环境；
- 局域网 Linux OpenSSH 服务器。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P10-01 | Liberty Freedom 100 接线和终端参数确认 | 接线/配置记录 |
| P10-02 | 执行 AT-01～AT-26 | 验收记录 |
| P10-03 | 24 小时 soak | soak 报告 |
| P10-04 | 100 次上下电 | 启动可靠性报告 |
| P10-05 | 网络抖动/AP 重启/SSH 重启 | 恢复报告 |
| P10-06 | 长线/9600 稳定性 | 兼容性报告 |
| P10-07 | 内存/堆/PSRAM 趋势 | 资源报告 |
| P10-08 | 全量回归 | 回归报告 |

**交付物：** 端到端验收报告、soak 报告、兼容性报告、候选固件。

**退出标准：**

- 全部 P0 验收用例通过；
- 24h soak 通过；
- 无 S1/S2 缺陷；
- 性能/内存达标；
- Liberty Freedom 100 实机可用。

**对应测试：** `P10-T01` ～ `P10-T14`。

**风险：**

- 真实终端差异：记录型号/固件/字符集，必要时调整映射；
- 长线干扰：使用屏蔽/隔离；
- soak 发现内存泄漏：用 `heap_caps_get_minimum_free_size` 定位；
- 测试环境不稳定：准备备用 AP/服务器。

---

### P11 发布准备

**目标：** 形成可复现、可安装、可维护的 v1.0 候选版本。

**任务分解：**

| 编号 | 任务 | 交付物 |
|---|---|---|
| P11-01 | 版本号 / Git tag | v1.0.0-rc1 |
| P11-02 | Release 构建（固定 IDF/组件版本） | 固件 bin + map |
| P11-03 | 校验和/签名 | SHA256 |
| P11-04 | 用户手册/接线图/菜单说明 | docs |
| P11-05 | 已知限制/兼容性列表 | docs |
| P11-06 | 许可证/SBOM | LICENSE/NOTICE |
| P11-07 | 从零烧录/恢复出厂验证 | 发布检查表 |

**交付物：** 发布包、用户手册、兼容性列表、SBOM。

**退出标准：**

- 发布包完整；
- 从零烧录可用；
- 文档与固件一致；
- 无 S1/S2 缺陷；
- 发布评审通过。

**对应测试：** `P11-T01` ～ `P11-T07`。

---

## 6. 进度与资源

### 6.1 参考排期（单人）

| 周次 | 主要工作 | 里程碑 |
|---|---|---|
| 第 1 周 | P0 工程骨架、P1 UART 回环 | 开发板可收发 |
| 第 2 周 | P2 配置/NVS、P4 Wi-Fi | 配置可保存、能联网 |
| 第 3 周 | P3 菜单、P5 VT100 启动 | 菜单可用、适配层单测通过 |
| 第 4 周 | P6 SSH 基础通道 | 能执行远程命令 |
| 第 5–6 周 | P7 交互式会话、P5 收尾 | Tera Term 可操作 shell |
| 第 7 周 | P8 状态机、按键、LED | 自动连接、菜单挂起 |
| 第 8 周 | P9 诊断/安全/恢复 | 可观测、可恢复 |
| 第 9–10 周 | P10 Liberty Freedom 100、24h soak | 验收通过 |
| 第 11 周 | P11 发布准备 | v1.0.0-rc1 |

### 6.2 工作量汇总

| 阶段 | 参考工作量 | 可并行 |
|---|---|---|
| P0 | 1–2 天 | — |
| P1 | 2–3 天 | — |
| P2 | 2–3 天 | P5 |
| P3 | 3–5 天 | P4、P5 |
| P4 | 2–3 天 | P3、P5 |
| P5 | 4–6 天 | P2–P4 |
| P6 | 3–5 天 | P5 |
| P7 | 5–8 天 | — |
| P8 | 4–6 天 | — |
| P9 | 3–5 天 | — |
| P10 | 5–10 天 | — |
| P11 | 2–3 天 | — |
| **合计** | **约 36–59 人天** | 不含缓冲 |

### 6.3 关键路径

```text
P0 → P1 → P2 → P3 → P4 → P6 → P7 → P8 → P9 → P10 → P11
```

- 关键路径在 SSH 交互式会话（P6→P7）和 Liberty Freedom 100 集成（P10）；
- P5 应尽早并行启动，避免后期集中暴露 VT100 兼容问题；
- 建议第 1 周就准备好局域网 Ubuntu Server 26.04 LTS 和 Tera Term 环境。

### 6.4 进度记录

| 阶段 | 完成日期 | 实际工时 | 结果 | 备注 |
|---|---|---|---|---|
| P0 | 2026-11-04 | 约 0.5 天 | 通过 | ESP-IDF v5.5.6；libssh2 1.1.0 编译通过；16 MB Flash / 8 MB Octal PSRAM 实测正常；COM6（CH343）烧录与心跳日志正常；镜像 202,241 字节 |
| P1（软件） | 2026-11-04 | 约 0.5 天 | 部分通过 | UART1 驱动 + RX/TX 环形缓冲 + 错误统计完成；内部回环 9600/19200/38400/57600/115200 8N1 与 9600 7E1 全部 PASS；按键 GPIO4 消抖完成；外部回环/RS-232/LED 待硬件 |
| P1（外部回环） | 2026-11-26 | 约 0.1 天 | 通过 | GPIO17↔GPIO18 杜邦线外部回环：9600～115200 8N1 与 9600 7E1 六项全部 PASS，`rx_ovf/tx_drop/frame/parity/break/fifo` 全为 0 |
| P1（持续吞吐） | 2026-11-26 | 约 0.4 天 | 通过 | soak 600 s/阶段：9600 950 B/s（570,368 B）、115200 11,130 B/s（6,678,528 B），逐字节零失配，错误计数全 0 |

> P0 剩余 P1 优先级项（host 单元测试框架、CI）在 P1/P11 阶段补齐。
>
> **P1 遗留硬件项：** RS-232 电平与线序（需 MAX3232 + USB-RS232 适配器）、按键实物验证、板载 LED 引脚确认（GPIO48 vs GPIO38）。外部回环与 10 分钟持续吞吐已于 2026-11-26 通过。这些项不阻塞 P2（配置模型与 NVS）。
>
> **P1 期间修复的问题：** FreeRTOS 默认 tick 100 Hz 使 `pdMS_TO_TICKS(2)` 为 0，UART 发送任务忙等触发看门狗；已改为 `CONFIG_FREERTOS_HZ=1000` 并统一使用最小 1 tick 的延时封装。

---

## 7. 开发环境与准备

### 7.1 软件环境

1. 用 EIM 安装 ESP-IDF v5.5.6（详见 `docs/esp-idf-getting-started.md`）；
2. VS Code 安装 ESP-IDF 扩展并指向 EIM 的 IDF 路径；
3. 验证 `idf.py --version`；
4. 创建 `firmware/` 工程并 `idf.py set-target esp32s3`；
5. 在 `menuconfig` 中确认：
   - Flash size = 16 MB；
   - PSRAM = Octal SPI PSRAM；
   - CPU 240 MHz；
   - FreeRTOS tick = 1000 Hz；
   - 分区表使用自定义 `partitions.csv`。

> **本机环境（2026-11-04 实测）**：ESP-IDF 位于 `D:\Tools\Elec\esp\v5.5.6\esp-idf`，Python 环境位于 `C:\Espressif\tools\python\v5.5.6\venv`。每次打开新终端先执行：
> `& "C:\Espressif\tools\Microsoft.v5.5.6.PowerShell_profile.ps1"`
> 不要使用 `export.ps1`，它默认查找 `%USERPROFILE%\.espressif`，与本机 EIM 布局不符。
> 开发板 USB-UART 实测为 **CH343（COM6）**；控制台配置为 UART0 主 + USB Serial/JTAG 辅助，终端 UART1 不受影响。

### 7.2 硬件准备

| 物品 | 数量 | 备注 |
|---|---|---|
| ESP32-S3-DevKitC-1 N16R8 | 1 | 主控 |
| MAX3232 3.3 V 模块 | 1 | 至少 2 路驱动/接收；芯片级接线见 `docs/hardware-wiring.md` |
| DB9 母座/DB25 适配器 | 1 套 | 按终端接口 |
| USB-RS232 适配器 | 1 | FTDI/CH340，用于 Tera Term |
| 杜邦线/breakout | 若干 | 联调测量 |
| 万用表 | 1 | 电平/通断 |
| 示波器/逻辑分析仪 | 可选 | 时序/流控 |
| Liberty Freedom 100 | 1 | P10 使用，DB25 |
| 15 米 RS-232 线 | 可选 | 长线测试 |

### 7.3 局域网 Ubuntu Server 26.04 LTS 准备

```bash
sudo apt update
sudo apt install openssh-server
sudo systemctl enable ssh
sudo systemctl start ssh
sudo adduser sshtest
sudo passwd sshtest
```

确认 `/etc/ssh/sshd_config`：

```text
PasswordAuthentication yes
PermitRootLogin no
```

重启并确认监听：

```bash
sudo systemctl restart ssh
ss -tlnp | grep :22
```

从开发板所在 Wi-Fi 网段测试连通性（在另一台 PC 上）：

```bash
ssh sshtest@192.168.1.50
```

主机密钥轮换测试前先备份：

```bash
sudo cp -a /etc/ssh /etc/ssh.bak
sudo rm /etc/ssh/ssh_host_*
sudo ssh-keygen -A
sudo systemctl restart ssh
```

测试完成后恢复：

```bash
sudo rm -rf /etc/ssh
sudo mv /etc/ssh.bak /etc/ssh
sudo systemctl restart ssh
```

### 7.4 Tera Term 配置

| 项目 | 设置 |
|---|---|
| 连接方式 | Serial，选择 USB-RS232 的 COM 口 |
| 波特率 | 9600（基线）、115200（吞吐测试） |
| 数据位/校验/停止位 | 8 / None / 1 |
| 流控 | None（本期基线）；RTS/CTS、XON/XOFF 为 P2 可选 |
| 终端类型 | VT100 |
| 字符集 | 默认（测试 ASCII 与 UTF-8 降级） |
| 换行 | 接收 CRLF，发送 CR |
| 日志 | 开启，保存原始字节用于比对 |

---

## 8. 配置管理与发布

### 8.1 仓库

- 当前目录尚未初始化 Git，P0 第一步执行 `git init`；
- 提交 `firmware/`、`tests/`、`docs/`、`.github/`；
- 忽略 `build/`、`sdkconfig`、`.vscode/`、日志和本地测试数据。

### 8.2 版本锁定

- `main/idf_component.yml` 使用精确版本：

```yaml
dependencies:
  skuodi/libssh2_esp:
    version: "==1.1.0"
```

- 记录 ESP-IDF 版本（`v5.5.6`）和工具链版本；
- `sdkconfig.defaults` 提交到仓库，`sdkconfig` 不提交；
- 分区表提交到仓库。

### 8.3 发布产物

| 产物 | 说明 |
|---|---|
| `ESPSerialSSH-v1.0.0.bin` | 合并后的固件 |
| `ESPSerialSSH-v1.0.0.map` | 符号表 |
| `size-report.txt` | `idf.py size-components` 输出 |
| `SHA256SUMS` | 校验和 |
| `LICENSE` / `NOTICE` | 许可证与第三方组件 |
| 用户手册 | 接线、菜单、默认值、恢复出厂 |

---

## 9. 风险与应对

| 风险 | 影响 | 概率 | 应对 |
|---|---|---|---|
| libssh2_esp 与 IDF 5.5.6/mbedTLS 不兼容 | P6 阻塞 | 中 | P0/P6 第一任务编译示例；失败则直接集成 libssh2 或评估 libssh |
| SSH 内存不足 | 会话崩溃 | 中 | 启用 PSRAM、减小窗口/缓冲、监控 heap |
| RS-232 线序/DTE-DCE 错误 | 无法通信 | 中 | P1 用 breakout 测量；提供接线图 |
| 终端要求 DSR/DCD | 收不到数据 | 中 | 硬件驱动 DSR/DCD；诊断页显示信号 |
| VT100 字符集差异 | 框线/字符显示异常 | 中 | P5 黄金用例；P10 实机调整 |
| 全屏程序残留 | 体验受限 | 高 | 文档说明；可选清屏模拟 |
| 串口波特率配错 | 无法进菜单 | 中 | P9 救援模式；上电按键 |
| Wi-Fi 干扰/断线 | 会话中断 | 中 | 重连退避；RSSI 诊断；测试多信道 |
| N16R8 PSRAM 配置错误 | 内存不足/启动异常 | 低 | P0 确认 Octal PSRAM 配置和启动日志 |
| 测试环境不稳定 | 结果不可信 | 低 | 固定 AP/服务器；记录环境 |
| 进度延期 | 发布推迟 | 中 | 优先 P0/P1；P2 功能可延后 |

---

## 10. 已确认事项与遗留问题

### 10.1 已确认（2026-11-04）

| 编号 | 问题 | 确认结果 | 影响 |
|---|---|---|---|
| Q-01 | 终端型号与接口 | **Liberty Freedom 100**（VT100 兼容），**DB25** | 准备 DB25 转 DB9；确认连接器性别 |
| Q-02 | 串口参数 | **9600 8N1，80×24** | 默认配置；7E1/132 列不作 P0 |
| Q-03 | DSR/DCD | 暂未知 | GPIO7/15 预留，P10 实机确认 |
| Q-04 | 流控 | **none** | 无流控基线；RTS/CTS、XON/XOFF 降为 P2 |
| Q-05 | SSH 服务器 | **Ubuntu Server 26.04 LTS + OpenSSH** | 现代算法，局域网测试 |
| Q-06 | 旧算法兼容 | 不需要，最简化 | 不实现兼容模式 |
| Q-07 | 加密 | 不需要，最简化 | 不启用 Flash/NVS 加密 |
| Q-08 | OTA/私钥/SCP/多会话/Web | 不需要，最简化 | 保持非目标，仅预留接口 |

### 10.2 遗留问题

| 编号 | 问题 | 影响 | 处理 |
|---|---|---|---|
| R-01 | Liberty Freedom 100 的 DB25 连接器性别和完整线序 | P1/P10 | 接线前用 breakout 逐根测量 |
| R-02 | 终端是否要求 DSR/DCD 有效 | P1/P10 | 预留 GPIO7/15，P10 实机验证 |
| R-03 | 终端 SET-UP 的字符集/UK 替换设置 | P5/P10 | P10 实机确认，必要时调整映射 |
| R-04 | 主机密钥首次连接是否静默 TOFU | P6 | 默认 TOFU，菜单可查看/更新 |
| R-05 | 是否需要外壳/面板 | 发布 | 不影响固件 P0 |

---

## 11. 变更记录

| 版本 | 日期 | 说明 |
|---|---|---|
| v1.0 | 2026-11-04 | 基于已确认条件（N16R8、真实 VT100 9600、局域网 Linux SSH 主机、Tera Term 先行）形成正式开发计划；测试细节拆分至 `docs/test-plan.md` |
| v1.1 | 2026-11-04 | 更新 Q-01～Q-08：Liberty Freedom 100/DB25、9600 8N1/80×24、无流控、Ubuntu Server 26.04 LTS；按最简化原则移除旧算法兼容与 Flash/NVS 加密任务 |
| v1.2 | 2026-11-04 | 回填 P0 执行结果：ESP-IDF v5.5.6 构建通过、libssh2 1.1.0 编译通过、16 MB Flash/8 MB PSRAM 实测正常、CH343 COM6 烧录成功；补充本机环境与进度记录 |
| v1.3 | 2026-11-04 | 回填 P1 软件结果：UART1 驱动/环形缓冲/错误统计/按键消抖完成，内部回环 6 组配置全部通过；记录 FreeRTOS tick 修复与遗留硬件项 |
| v1.4 | 2026-11-26 | 回填 P1 外部回环结果：GPIO17↔GPIO18 杜邦线，9600～115200 8N1 与 9600 7E1 六项全部通过，错误计数全 0 |
| v1.5 | 2026-11-26 | 回填 P1 持续吞吐结果：soak 600 s/阶段，9600 950 B/s、115200 11,130 B/s，逐字节零失配；新增 soak 任务与采集脚本说明 |
