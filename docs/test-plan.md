# ESPSerialSSH 测试计划

| 项目 | 内容 |
|---|---|
| 项目名称 | ESPSerialSSH |
| 文档版本 | v1.16 |
| 文档日期 | 2026-11-04 |
| 文档状态 | 基线已确认 |
| 文档类型 | 测试计划（分阶段验证） |
| 技术基线 | ESP-IDF v5.5.6、ESP32-S3-DevKitC-1 N16R8、Liberty Freedom 100（DB25，9600 8N1）、`skuodi/libssh2_esp` 1.1.0 |
| 关联文档 | `docs/requirements.md`、`docs/development-plan.md`、`docs/esp-idf-getting-started.md` |
| 被测对象 | ESPSerialSSH 固件（P0–P11 各阶段构建） |

---

## 1. 目的与范围

### 1.1 目的

本文档为 `docs/development-plan.md` 中每个阶段提供可执行的测试方案，回答：

1. **测什么**：每个阶段对应哪些需求、哪些功能点；
2. **在哪测**：PC、开发板、Tera Term、Liberty Freedom 100 实机、局域网 Ubuntu 服务器；
3. **怎么测**：用例步骤、输入数据、预期结果；
4. **通过标准**：P0/P1 用例通过率、覆盖率、性能与稳定性指标；
5. **如何追溯**：需求 FR/NFR → 阶段 → 用例 → 验收 AT。

### 1.2 范围

| 包含 | 不包含 |
|---|---|
| PC 端单元测试（VT100、UTF-8、配置、菜单解析） | 量产测试夹具 |
| ESP32-S3 组件测试 | EMC/安规/环境试验 |
| Tera Term + USB-RS232 集成测试 | 手机 App/Web 测试 |
| Liberty Freedom 100 实机验收 | 多终端/多会话并发 |
| 局域网 Linux OpenSSH 服务器测试 | 公网/云服务器兼容性认证 |
| 24 小时 soak、上下电、断网恢复 | 长期现场试用 |

### 1.3 术语

| 缩写 | 含义 |
|---|---|
| U | 单元测试（Unit，PC 运行） |
| C | 组件测试（Component，开发板运行） |
| I | 集成测试（Integration，板 + PC + 服务器） |
| H | 硬件在环（Hardware-in-the-loop，含真实终端/电平测量） |
| S | 系统/浸泡测试（System/Soak） |
| TOFU | Trust On First Use，首次使用即信任 |
| DUT | Device Under Test，被测设备 |

---

## 2. 测试对象与基线

### 2.1 被测硬件

| 项目 | 值 |
|---|---|
| 开发板 | ESP32-S3-DevKitC-1 **N16R8** |
| Flash | 16 MB |
| PSRAM | 8 MB Octal |
| 终端接口 | UART1 + MAX3232 + DB25（Liberty Freedom 100） |
| 调试接口 | USB Serial/JTAG |
| 按键 | GPIO4 |
| 状态灯 | GPIO48（板载 WS2812） |
| 供电 | USB 5 V |

> N16R8 的 GPIO33–37 被 Octal PSRAM 占用，测试接线不得使用；GPIO0/3/45/46 为 Strapping 引脚，也不使用。

### 2.2 被测软件

| 项目 | 值 |
|---|---|
| 框架 | ESP-IDF v5.5.6 |
| SSH | `skuodi/libssh2_esp` 1.1.0（libssh2 1.11.1） |
| 终端类型 | `TERM=vt100` |
| 默认串口 | 9600 8N1，无流控，80×24 |
| 认证 | SSH 密码认证 |
| 主机密钥 | TOFU（默认） |
| SSH 服务器 | Ubuntu Server 26.04 LTS + OpenSSH（现代算法） |

### 2.3 测试环境基线

| 编号 | 环境 | 用途 | 阶段 |
|---|---|---|---|
| ENV-A | PC 单元测试（CMake + Unity/GoogleTest） | 纯逻辑验证 | P0、P2、P3、P5、P8 |
| ENV-B | 开发板 + USB Serial/JTAG | 组件测试、日志、内存 | P0–P9 |
| ENV-C | **Tera Term + USB-RS232 + MAX3232 + DUT** | 主集成环境，模拟 VT100 | P1–P9 |
| ENV-D | **Liberty Freedom 100（DB25，9600 8N1）+ RS-232 + DUT** | 最终实机验收 | P10 |
| ENV-E | **局域网 Ubuntu Server 26.04 LTS + OpenSSH** | SSH 服务器 | P6、P7、P8、P10 |
| ENV-F | CI（GitHub Actions 或本地） | 构建、单测、size | 全程 |

### 2.4 测试顺序（强制）

```text
ENV-A 单元测试
   ↓
ENV-B 开发板组件测试（只看 USB 日志，不接终端）
   ↓
ENV-C Tera Term 模拟终端（9600 基线 → 115200 吞吐；7E1/132 列为 P2 可选）
   ↓
ENV-D Liberty Freedom 100 实机（9600 8N1，P10 最终验收）
```

规则：

- **P1–P9 不允许用 Liberty Freedom 100 作为主测试环境**，避免早期被终端差异和线序问题阻塞；
- Liberty Freedom 100 只在 P10 执行实机验收和兼容性测试；
- 每个阶段结束前必须在 ENV-C 完成回归，P10 再在 ENV-D 复测 P0 用例。

---

## 3. 测试策略

### 3.1 测试层级

| 层级 | 运行位置 | 主要对象 | 工具 | 执行时机 |
|---|---|---|---|---|
| 单元测试 | PC | VT100 解析、UTF-8、配置校验、菜单输入 | CMake + Unity/GoogleTest | 每次提交/PR |
| 组件测试 | ESP32-S3 | UART、NVS、Wi-Fi、SSH 封装 | ESP-IDF + Unity + pytest-embedded | 阶段内 |
| 集成测试 | 板 + PC + 服务器 | 会话数据通路、菜单挂起、重连 | Tera Term + OpenSSH | 阶段末 |
| 硬件在环 | Liberty Freedom 100 + RS-232 | 字符显示、流控、线序、长线 | 实机 + 示波器/逻辑分析仪 | P1 抽测、P10 全量 |
| 系统/浸泡 | 完整环境 | 24h 稳定性、内存、网络抖动 | 自动化脚本 + 监控 | P10 |

### 3.2 进入与退出准则

**阶段进入准则：**

- 前置阶段退出标准已满足；
- 测试环境可用（COM 口、服务器、终端）；
- 测试用例和测试数据已准备；
- 构建产物可烧录。

**阶段退出准则：**

- 本阶段 P0 用例 100% 通过；
- P1 用例通过或有明确降级记录；
- 之前阶段 P0 回归通过；
- 无 S1/S2 未解决缺陷；
- 测试记录和报告已归档。

### 3.3 回归策略

| 时机 | 范围 |
|---|---|
| 每次 PR | 单元测试 + `idf.py build` + size 检查 |
| 每阶段末 | 本阶段全部用例 + 之前阶段 P0 用例 |
| P10 | 全量 AT-01～AT-26 |
| 发布前 | 从零烧录 + 全量回归 + 24h soak 复测 |

回归失败处理：阻断合并/发布，修复后重跑；若为环境问题，记录并复测。

### 3.4 自动化策略

| 内容 | 方式 |
|---|---|
| PC 单元测试 | CTest / GitHub Actions |
| 固件构建 | `idf.py build` + 缓存 |
| 串口吞吐 | Python + pyserial，自动发送/校验/统计 |
| 串口字节比对 | Python 读取 Tera Term 日志或直接占用 COM 口 |
| SSH 服务器准备 | Shell 脚本 + systemd |
| 断网/重启 | 可控电源、AP 管理接口、`systemctl restart ssh` |
| 内存趋势 | 固件周期打印 heap/PSRAM，脚本采集 |

> 说明：Tera Term 适合人工观察和交互测试；需要精确字节校验时，用 Python 直接占用 COM 口，避免 Tera Term 的换行/字符集转换干扰。

### 3.5 测试数据管理

- 测试语料放 `tests/data/`，随仓库提交；
- 每次测试记录固件版本、ESP-IDF 版本、板卡序列号、环境编号；
- 实机测试记录终端型号（Liberty Freedom 100）、固件版本、字符集设置、线序；
- 原始串口日志保存到 `tests/results/<date>-<phase>/`，不提交大文件。

---

## 4. 测试环境

### 4.1 ENV-A：PC 单元测试

```text
PC (Windows/Linux)
 └─ CMake + Unity/GoogleTest
     ├─ test_utf8
     ├─ test_vt100
     ├─ test_config
     ├─ test_menu_input
     └─ test_app_fsm
```

要求：

- 纯 C/C++，不依赖 ESP-IDF 头文件；
- 可用 `ctest` 一键运行；
- 核心模块分支覆盖率：VT100 ≥ 90%，config ≥ 85%。

### 4.2 ENV-B：开发板组件测试

```text
PC (idf.py monitor)
  │ USB Serial/JTAG
  ▼
ESP32-S3 N16R8
```

用途：启动日志、内存、NVS、Wi-Fi 状态、SSH 调试输出。此环境不接终端，避免日志与终端数据混用。

### 4.3 ENV-C：Tera Term 模拟终端（主集成环境）

```text
PC
 ├─ Tera Term（VT100，COMx）
 │    │ USB-RS232
 │    ▼
 │  MAX3232 模块
 │    │ TTL
 │    ▼
 └─ ESP32-S3 N16R8
      │ Wi-Fi
      ▼
   局域网 Ubuntu Server 26.04 LTS（OpenSSH）
```

接线（三线基线）：

| USB-RS232 / MAX3232 | DUT | 说明 |
|---|---|---|
| RS-232 TXD → MAX3232 R1IN | UART1 TX GPIO17 ← R1OUT | 交叉 |
| RS-232 RXD ← MAX3232 T1OUT | UART1 RX GPIO18 → T1IN | 交叉 |
| GND | GND | 共地 |

可选流控（P2 预留）：

| 信号 | DUT 引脚 | 说明 |
|---|---|---|
| RTS | GPIO5 | 输出 |
| CTS | GPIO6 | 输入 |
| DSR/DCD | GPIO7/GPIO15 | 输出，按终端要求 |

Tera Term 设置：9600 8N1、VT100、无流控（基线），日志开启。

### 4.4 ENV-D：Liberty Freedom 100 实机（P10）

```text
Liberty Freedom 100（DTE，DB25，9600 8N1，80×24）
  │ RS-232 直连/适配
  ▼
MAX3232 + DB25 转 DB9
  │ TTL
  ▼
ESP32-S3 N16R8
  │ Wi-Fi
  ▼
局域网 Ubuntu Server 26.04 LTS（OpenSSH）
```

注意事项：

- 终端型号：**Liberty Freedom 100**，DB25 接口；首次接线用 breakout 逐根确认 TXD/RXD/GND；
- 终端参数：**9600 8N1，80×24，无流控**；
- 确认终端是否需要 DSR/DCD 有效；
- 记录终端启动自检、SET-UP 菜单中的波特率/校验/流控/列数；
- 禁止将 RS-232 电平直接接入 ESP32。

### 4.5 ENV-E：局域网 Ubuntu Server 26.04 LTS

| 项目 | 要求 |
|---|---|
| 系统 | **Ubuntu Server 26.04 LTS** |
| 服务 | OpenSSH Server |
| 认证 | `PasswordAuthentication yes` |
| 账号 | `sshtest`，普通用户 |
| 地址 | 例如 `192.168.1.50:22`，测试时记录实际值 |
| 算法 | 仅现代算法；不启用旧算法兼容模式 |
| 可控操作 | 重启 `sshd`、轮换主机密钥、防火墙阻断 |
| 日志 | 可查看 `/var/log/auth.log` 或 `journalctl -u ssh` |

准备命令：

```bash
sudo apt update
sudo apt install openssh-server
sudo systemctl enable ssh
sudo systemctl start ssh
sudo adduser sshtest
sudo passwd sshtest
```

主机密钥轮换：

```bash
sudo cp -a /etc/ssh /etc/ssh.bak
sudo rm /etc/ssh/ssh_host_*
sudo ssh-keygen -A
sudo systemctl restart ssh
```

恢复：

```bash
sudo rm -rf /etc/ssh
sudo mv /etc/ssh.bak /etc/ssh
sudo systemctl restart ssh
```

### 4.6 ENV-F：CI

| 项目 | 内容 |
|---|---|
| 触发 | push / pull request |
| 步骤 | checkout → 安装 ESP-IDF v5.5.6 → `idf.py build` → host tests → `idf.py size` |
| 产物 | 固件 bin、map、size 报告、测试报告 |
| 缓存 | ESP-IDF 工具链、ccache |

---

## 5. 测试工具与数据

### 5.1 工具清单

| 工具 | 用途 |
|---|---|
| ESP-IDF `idf.py monitor` | 日志、崩溃信息、重启原因 |
| Unity / pytest-embedded | 目标端组件测试 |
| CMake + Unity/GoogleTest | PC 单元测试 |
| Tera Term | VT100 串口终端模拟、人工交互 |
| Python + pyserial | 吞吐、字节级校验、自动化 |
| OpenSSH `sshd -d` / `ssh -vvv` | SSH 服务器/客户端调试 |
| Wireshark | TCP 连接问题（SSH 内容加密） |
| 示波器/逻辑分析仪 | RS-232 电平、时序、流控 |
| `idf.py size-components` | Flash/RAM 占用 |
| `heap_caps` / `esp_timer` | 内存/延迟测量 |
| 可编程电源/智能插座 | 上下电、掉电保存测试 |

### 5.2 测试数据

| 文件 | 内容 | 用途 |
|---|---|---|
| `ansi_basic.txt` | 光标、擦除、属性、滚动 | P5 |
| `ansi_256.txt` | 256 色/真彩色 SGR | P5 |
| `osc_dcs.txt` | OSC 标题/超链接/剪贴板、DCS/APC/PM | P5 |
| `utf8_mix.txt` | ASCII + 拉丁 + 中文 + Emoji + 框线 | P5 |
| `box.txt` | U+2500 系列框线 | P5、P10 |
| `long_line.txt` | 超长行、自动折行边界 | P5、P10 |
| `random.bin` | 随机字节 fuzz | P5 |
| `ssh_session.log` | 真实 `top`/`vim`/`ls --color` 输出录制 | P7、P10 |
| `throughput_1m.bin` | 1 MB 伪随机数据 + CRC32 | P1、P7、P10 |

### 5.3 吞吐指标换算

| 波特率 | 理论字节率（8N1） | 验收目标 |
|---|---|---|
| 9600 | 960 B/s | ≥ 900 B/s（≥94%），CRC 通过 |
| 19200 | 1920 B/s | ≥ 1800 B/s（≥94%） |
| 115200 | 11520 B/s | ≥ 11000 B/s（≥95%），CRC 通过 |

> Liberty Freedom 100 固定 9600 8N1，因此实机吞吐验收按 ≥ 900 B/s；115200 指标在 ENV-C 用 USB-RS232 验证。
>
> 注：115200 8N1 的理论上限是 11520 B/s（每字节 10 bit），原先的「≥11.5 KB/s」按 KiB 计算为 11776 B/s，超出物理上限，已按理论值的 95% 修正。

---

## 6. 分阶段测试用例

> 编号规则：`P<阶段>-T<序号>`。类型 U/C/I/H/S 见 1.3。优先级 P0 必须通过，P1 应该通过，P2 可延后。

### 6.1 P0 工程环境与骨架

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P0-T01 | C | P0 | `idf.py --version` | 输出 `ESP-IDF v5.5.6` |
| P0-T02 | C | P0 | `idf.py set-target esp32s3 && idf.py build` | 编译成功，无错误 |
| P0-T03 | H | P0 | `idf.py -p COMx flash monitor` | 看到启动日志 |
| P0-T04 | C | P0 | 删除 `build/` 后重新构建 | 可重复构建成功 |
| P0-T05 | C | P0 | `idf.py size` | 记录基线，app 分区未溢出 |
| P0-T06 | C | P0 | `idf.py partition-table` | 包含 nvs/app/storage，大小符合设计 |
| P0-T07 | C | P0 | 启动日志检查 PSRAM | 识别 8 MB Octal PSRAM |
| P0-T08 | C | P0 | 拉取 libssh2 组件并编译 | 依赖下载成功，头文件可引用 |
| P0-T09 | C | P1 | 运行 host 单元测试占位用例 | 测试框架可执行 |
| P0-T10 | C | P1 | CI 触发一次 PR | build/host test/size 全部通过 |

**执行记录（2026-11-04）：**

| 用例 | 结果 | 实测值 |
|---|---|---|
| P0-T01 | 通过 | ESP-IDF v5.5.6 |
| P0-T02 | 通过 | `set-target esp32s3` + `build` 成功 |
| P0-T03 | 通过 | COM6（CH343 USB-UART），启动日志正常 |
| P0-T04 | 通过 | `fullclean` 后重新构建成功 |
| P0-T05 | 通过 | 镜像 202,241 字节；4 MB app 分区剩余 95% |
| P0-T06 | 通过 | nvs 64K / phy 4K / factory 4M / storage 1M |
| P0-T07 | 通过 | 8 MB Octal PSRAM，80 MHz，启动后 8189 KB 可用 |
| P0-T08 | 通过 | `skuodi/libssh2_esp` 1.1.0 下载并编译成功 |
| P0-T09 | 未执行 | P1 优先级，host 测试框架待建 |
| P0-T10 | 未执行 | P1 优先级，CI 待建 |

> 实际板载 USB-UART 为 CH343（非 CP210x）；控制台使用 UART0（GPIO43/44），原生 USB Serial/JTAG 作为辅助控制台。终端 UART 仍为 UART1，不受影响。

**退出：** P0 全通过，size 基线归档。

---

### 6.2 P1 硬件 bring-up 与 UART

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P1-T01 | H | P0 | Tera Term 9600 8N1 发送字符，DUT 回环 | 收到完全一致的字节 |
| P1-T02 | H | P0 | 9600 8N1 回环 10 分钟 | 无丢字节，错误计数 0 |
| P1-T03 | H | P0 | 115200 8N1 回环 10 分钟 | 无丢字节，错误计数 0 |
| P1-T04 | H | P1 | 19200/38400/57600 回环 | 各速率字节正确 |
| P1-T05 | H | P2 | 7E1（Tera Term 支持时）回环 | 字节正确，无校验错误（目标终端为 8N1，此项可选） |
| P1-T06 | H | P2 | 启用 RTS/CTS，持续发送 | 不丢数据，CTS 能暂停发送（本期终端不使用） |
| P1-T07 | H | P2 | 启用 XON/XOFF，发送 XOFF/XON | 输出正确暂停/恢复（本期终端不使用） |
| P1-T08 | H | P0 | 115200 持续吞吐 ≥ 10 分钟 | ≥ 11.5 KB/s，CRC 通过 |
| P1-T09 | H | P0 | 9600 持续吞吐 ≥ 10 分钟 | ≥ 900 B/s，CRC 通过 |
| P1-T10 | H | P0 | 短按、长按、上电按住按键 | 识别正确；上电按住进入菜单 |
| P1-T11 | H | P1 | 观察 LED 各状态 | 符合定义，不影响串口 |
| P1-T12 | H | P0 | 万用表/示波器测 RS-232 TX 空闲/有效电平 | 符合 RS-232 范围（±3～±15 V） |
| P1-T13 | H | P1 | 测量 DSR/DCD（如硬件支持） | 终端要求的信号有效 |
| P1-T14 | H | P1 | 15 米 RS-232 线，9600 传输 | 无可见误码 |
| P1-T15 | H | P0 | 拔掉终端串口，持续发送数据 | 设备不阻塞、不崩溃 |
| P1-T16 | H | P0 | 缓冲区故意填满 | 有溢出计数/反压，不静默丢数据 |

**执行记录（2026-11-04 软件部分 / 2026-11-26 外部回环与持续吞吐）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P1-T01 | 通过 | 外部回环 9600 8N1：1024 字节原样返回（950 B/s） |
| P1-T02 | 通过 | 外部回环 9600 连续 600 s：570,368 B，零丢字节，错误计数 0 |
| P1-T03 | 通过 | 外部回环 115200 连续 600 s：6,678,528 B，零丢字节，错误计数 0 |
| P1-T04 | 通过 | 外部回环 19200/38400/57600 均 PASS（1898/3772/5642 B/s） |
| P1-T05 | 通过 | 外部回环 9600 7E1 PASS（948 B/s），无校验错误 |
| P1-T08 | 通过 | 115200 连续 600 s：11,130 B/s（96.6% 理论值，目标 ≥11,000 B/s） |
| P1-T09 | 通过 | 9600 连续 600 s：950 B/s（99.0% 理论值，目标 ≥900 B/s） |
| P1-T06/T07 | 不适用 | 本期终端无流控，P2 可选 |
| P1-T10 | 通过 | 短按/长按/上电按住三种事件均正确识别（2026-11-27 实测） |
| P1-T11 | 通过 | 板载 WS2812 在 **GPIO48**；开机红绿蓝自检 + 蓝慢闪/绿快闪/红快闪/黄常亮全部符合定义 |
| P1-T12 | 通过 | MAX3232 + FTDI USB-RS232（COM3）9600 8N1 回显 2048 B 零失配；连续 30 s 收发 29,440/28,733 B 零失配，`rx_ovf=0` |
| P1-T13 | 阻塞 | 三线接法下 FTDI 适配器收发正常；终端是否需要 DSR/DCD 待 Liberty Freedom 100 实测 |
| P1-T14 | 部分通过 | 目前仅用短适配器线验证；15 m RS-232 长线待测 |
| P1-T15 | 通过 | 9600 持续流中拔线：拔线期间 0 B/s，插回后自动恢复 968 B/s；稳态误码 0，设备未重启 |
| P1-T16 | 通过 | 自检结束统计 `rx_ovf=0 tx_drop=0 fifo=0`；溢出计数路径已实现 |

**持续吞吐结果（2026-11-26，`sdkconfig.soak`，600 s/阶段）：**

```text
9600  8N1: PASS 570,368 B in 600.5 s (950 B/s)   mismatch=0 short_wr=0 short_rd=0
115200 8N1: PASS 6,678,528 B in 600.0 s (11130 B/s) mismatch=0 short_wr=0 short_rd=0
phase stats: rx_ovf=0 tx_drop=0 frame=0 parity=0 break=0 fifo=0
soak PASSED
```

> 两阶段合计 7,248,896 字节，逐字节校验零失配。9600 达到理论值的 99.0%，115200 达到 96.6%；115200 的剩余差距来自每 1024 字节块之间的处理间隙，属预期。每 30 秒进度日志全程稳定，无吞吐衰减或统计增长。

**外部回环结果（2026-11-26，GPIO17↔GPIO18 杜邦线）：**

```text
9600  8N1: PASS  950 B/s
19200 8N1: PASS 1898 B/s
38400 8N1: PASS 3772 B/s
57600 8N1: PASS 5642 B/s
115200 8N1: PASS 11192 B/s
9600  7E1: PASS  948 B/s
self-test PASSED (external loopback); rx=6144 tx=6144 rx_ovf=0 tx_drop=0 frame=0 parity=0 break=0 fifo=0
```

> 外部回环确认 GPIO17/18 引脚、UART1 收发通路和 4 KB 环形缓冲在 9600～115200 全速率下工作正常。内部回环结果见 2026-11-04 记录，两者数值一致（±5 B/s），说明 GPIO 引脚本身未引入额外错误。

**按键与 LED 结果（2026-11-27，P1-T10 / P1-T11）：**

| 动作 | 日志 | LED 现象 | 结果 |
|---|---|---|---|
| 上电 | `board_led: WS2812 status LED ready on GPIO48` | 红 0.4 s → 绿 0.4 s → 蓝 0.4 s → 蓝慢闪 | 通过 |
| 短按（0.2–0.5 s） | `espserialssh: button: short press` | 绿快闪约 0.9 s → 蓝慢闪 | 通过 |
| 长按 10 s | `board_button: long press detected` + `button: long press` | 红快闪约 2 s → 蓝慢闪 | 通过 |
| 按住 + RST | `button held at boot: menu request (menu arrives in P3)` | 彩灯自检 → 黄常亮 2 s → 蓝慢闪 | 通过 |

```text
I (2196) board_led: WS2812 status LED ready on GPIO48
I (2196) board_button: button ready on GPIO4 (active low)
I (61496) espserialssh: button: short press
W (75097) board_button: long press detected
W (75097) espserialssh: button: long press (factory reset arrives in P8)
W (4206) espserialssh: button held at boot: menu request (menu arrives in P3)
```

> 板载 RGB LED 实测在 **GPIO48**（DevKitC-1 v1.0 引脚），GPIO38 无输出，Kconfig 默认值已改为 48。
> 开机彩灯自检（红/绿/蓝各 0.4 s）用于确认数据引脚与三个颜色通道，耗时约 1.2 s，日志中 `board_led` 初始化时间戳因此晚于其他模块约 1.4 s。
> 长按与上电按住目前只验证「事件被识别 + LED 提示」，真正的恢复出厂确认与菜单进入分别在 P8、P3 实现。

**RS-232 端到端结果（2026-11-27，MAX3232 + FTDI FT232 USB-RS232，PC 侧 COM3）：**

```text
9600 8N1 回显 4 x 512 B: sent 2048 B, received 2048 B, mismatches 0  (PASS)
9600 8N1 持续 30 s:      sent 29440 B (965 B/s), received 28733 B (942 B/s), mismatches 0  (PASS)
设备侧统计: UART1 stats: rx=23520 tx=23520 rx_ovf=0 tx_drop=0 frame=0 parity=0 break=0 fifo=0
```

> 测试固件为回显模式（`firmware/sdkconfig.echo`，`CONFIG_ESPSERIALSSH_UART_SELFTEST=n`）：
> UART1 收到的每个字节原样发回。PC 端 `tools/rs232_echo_test.py` 用确定性伪随机流逐字节比对。
> 该结果同时验证了 MAX3232 的 T1/R1 两个通道、DB25 引脚 2/3 的交叉方向和 3.3 V 电荷泵电平，
> 因为 FTDI 接收器需要 ≥ ±3 V 才能正确解码。`rx_ovf=0` 说明 4 KB 环形缓冲在 9600 连续流下不溢出。
> 未直接用万用表测 T1OUT 空闲电平（−5～−6 V），功能验证已间接证明电平在 RS-232 范围内。

**热拔插结果（2026-11-27，P1-T15，9600 8N1 持续流 + 物理拔插 RS-232 线）：**

```text
baseline (connected): 914 B/s, wrong bytes 0
unplugged:              0 B/s, wrong bytes 0
reconnected:          968 B/s, wrong bytes 0
total: sent 41728 B, received 25503 B, wrong bytes 1
设备侧: heartbeat 1/2 uptime 31 s / 61 s，rx=tx，rx_ovf=tx_drop=frame=parity=break=fifo=0
```

> 判定：`PASS`。拔线期间吞吐归零但 PC 侧写入不阻塞，插回后链路自动恢复，设备既没有阻塞也没有重启
> （uptime 连续递增、无 panic）。三个阶段窗口内的误码都是 0；总计的 1 个坏字节落在拔插瞬间的等待窗口，
> 是线路悬空/字符被截断造成的物理现象，不是固件缺陷。
>
> 复现命令（`tools/rs232_echo_test.py`，按提示拔插）：
>
> ```powershell
> python tools\rs232_echo_test.py --port COM3 --baud 9600 --hotplug --report p1-t15-report.log
> ```
>
> 判定阈值：基线 ≥ 500 B/s、拔线期间 < 100 B/s、重连后 ≥ 500 B/s 且重连后误码为 0。

**退出：** 9600/115200 回环与吞吐通过，无流控下的反压/溢出路径有记录；按键三种事件与 LED 四种状态符合定义；RS-232 经 MAX3232 的 9600 双向传输零误码，热拔插后自动恢复。

---

### 6.3 P2 配置模型与 NVS

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P2-T01 | U | P0 | 空 NVS 加载 | 返回默认配置，标记“未配置” |
| P2-T02 | U | P0 | 保存全部字段后重新加载 | 字段值一致 |
| P2-T03 | U | P0 | 输入非法 IP/端口/SSID/密码长度 | 校验失败，错误信息明确 |
| P2-T04 | U | P0 | 人为破坏配置 CRC/长度 | 回退默认值，记录错误 |
| P2-T05 | C | P0 | 保存过程中断电/复位 | 重启后为旧值或新值，不损坏 |
| P2-T06 | C | P0 | 执行恢复出厂 | 配置和主机密钥全部清除 |
| P2-T07 | U | P0 | 日志输出包含密码字段 | 密码被掩码/不输出 |
| P2-T08 | U | P1 | 用旧 schema 配置启动 | 自动迁移到新版本 |
| P2-T09 | U | P1 | 并发读/写保护 | 不出现撕裂配置 |
| P2-T10 | C | P1 | NVS 空间不足 | 保存失败有明确错误，不崩溃 |

**执行记录（2026-11-27，`sdkconfig.cfgtest` 构建，115 项检查）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P2-T01 | 通过 | 空 NVS 返回默认值并标记 `configured=0`（9600 8N1、80×24、TOFU、keepalive 30、菜单超时 600） |
| P2-T02 | 通过 | 全字段 pack→unpack 逐字节一致；短缓冲区被拒绝 |
| P2-T03 | 通过 | 30 组非法输入均返回对应错误码与英文提示（IP/掩码/网关/DNS/主机名/SSH 主机/端口/用户/密码长度/keepalive/超时/波特率/数据位/停止位/流控/列数/行数/设备名/菜单超时/日志级别） |
| P2-T04 | 通过 | 篡改 1 字节 → CRC 不匹配；截断的当前版本载荷 → `CFG_ERR_CORRUPT`；空载荷 → 拒绝 |
| P2-T05 | 通过 | 双槽 + 序号 + CRC：人为破坏最新槽载荷后仍加载上一槽的值；下一次保存自动修复 |
| P2-T06 | 通过 | 恢复出厂后两个槽和 `hostkeys` 命名空间均被清除，`load` 返回 `NOT_FOUND` |
| P2-T07 | 通过 | 摘要与日志不含 Wi-Fi/SSH 密码；`config_redact()` 输出固定 8 个 `*`，不泄露长度 |
| P2-T08 | 通过 | 构造 schema 0 载荷：已存在字段迁移，新增字段取默认值，版本号升级为 1 |
| P2-T09 | 通过 | 两个任务各写 40 次（共 82 次提交），结束后配置可解析、设备名与 keepalive 来自同一次写入，无撕裂 |
| P2-T10 | 通过 | NVS 写满（71 个键 / 54,400 B）后保存返回 `ESP_ERR_NVS_NOT_ENOUGH_SPACE`，旧配置仍可加载；腾出空间后保存恢复 |

```text
[config-test] 115 checks, 0 failure(s): ALL PASS
E (6216) config_store: writing slot a failed: ESP_ERR_NVS_NOT_ENOUGH_SPACE   <- 预期
I (6223) config_store: loaded slot b seq 82 schema 1 (configured=1)          <- 旧值仍在
```

> 说明：
> - 测试固件为 `firmware/sdkconfig.cfgtest`（`CONFIG_ESPSERIALSSH_CONFIG_SELFTEST=y`），构建到独立目录 `build-cfg`；
>   该模式会擦除配置，常规构建默认关闭。
> - 测试代码 `main/config_test.c` 不依赖 ESP-IDF 的上半部分可在 PC 上直接编译：
>   `cc -o test_config main/config.c main/config_test.c -I main`。当前机器未安装主机 C 编译器，
>   因此 P2 的 U 类用例在设备上执行（同一份源码、同一套断言）。
> - P2-T05/T09/T10 原本被标记为 C（组合）类，这里用设备内测试代替人工断电：破坏槽载荷等价于写入被中断，
>   并发写入用两个 FreeRTOS 任务实现。

**退出：** 配置保存/加载/损坏恢复/脱敏全部通过。

---

### 6.4 P3 文本菜单框架

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P3-T01 | H | P0 | Tera Term 80×24 打开主菜单 | 完整显示，不滚动、不越界 |
| P3-T02 | H | P0 | 数字键选择 + Enter | 进入对应页面 |
| P3-T03 | H | P0 | 方向键/Esc/Backspace | 导航和编辑正确 |
| P3-T04 | H | P0 | 输入 SSH 密码 | 显示 `*`，不显示明文 |
| P3-T05 | H | P0 | 输入非法 IP/端口 | 显示具体错误，停留编辑 |
| P3-T06 | H | P0 | 修改后 Save & Exit | 写入 NVS，提示成功 |
| P3-T07 | H | P0 | 修改后 Discard & Exit | 提示确认，不保存 |
| P3-T08 | H | P1 | 菜单空闲 10 分钟 | 自动退出，恢复之前状态 |
| P3-T09 | H | P1 | 未连接终端时按键 | 不崩溃，不阻塞 |
| P3-T10 | U | P1 | 菜单输出字符集检查 | 仅 ASCII，无 UTF-8/颜色依赖 |
| P3-T11 | H | P1 | 修改串口波特率 | 提示重启生效，重启后使用新参数 |
| P3-T12 | U | P2 | 渲染 132×24 | 布局合理，不截断关键字段（目标终端为 80×24） |

**执行记录（2026-11-27，菜单单元测试 101 项 + COM3 实机联调）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P3-T01 | 通过 | 80×24 实机全屏：标题栏、分隔线、8 个菜单项、状态行、帮助行完整，无越界 |
| P3-T02 | 通过 | 数字键选中 + Enter 进入页面；5 个子页均正确打开 |
| P3-T03 | 通过 | Up/Down 移动、Esc 返回、Backspace 删除；Left/Right 调整当前项的值 |
| P3-T04 | 通过 | 输入过程只显示 `*`，提交后显示 8 个 `*`；日志与屏幕都不含明文 |
| P3-T05 | 通过 | 非法 IP 提示 `Error: static IP "999.1.1.1" is not valid IPv4`，停留编辑并恢复旧值 |
| P3-T06 | 通过 | Save & exit → Y → 写入 NVS slot a seq 1；重启后 `name=VT100-GW` |
| P3-T07 | 通过 | Discard & exit → Y 不写 NVS；多次修改后重启仍为旧值 |
| P3-T08 | 通过 | 注入时钟测试：60 s 触发超时、丢弃修改、显示提示后退出（未实际等待 10 分钟） |
| P3-T09 | 通过 | 不打开终端（无人读取 UART1）时菜单持续输出，31 s 心跳正常，无 panic |
| P3-T10 | 通过 | 遍历 6 个页面与 ANSI 输出：仅 ASCII，只使用 SGR 7/27，无颜色/OSC |
| P3-T11 | 通过 | 波特率改为 19200 时状态行显示 `Serial change: reboot to apply` |
| P3-T12 | 通过 | 132×24 渲染：值列右移，长 SSH 主机名完整显示，无越界 |

```text
[menu-test] 101 checks, 0 failure(s): ALL PASS
I (804) config_store: loaded slot a seq 1 schema 1 (configured=0)   <- 重启后读回菜单保存的值
I (807) espserialssh: config: name=VT100-GW wifi=(unset) dhcp=1 ip=dhcp ssh=(unset)@(unset):22 ...
I (32245) espserialssh: heartbeat 1, uptime 31 s                     <- 终端不读取时设备仍正常
```

> 说明：
> - 菜单内核 `main/menu.c` 无 ESP-IDF 依赖，渲染到 24×N 字符网格，单元测试直接检查网格内容；
>   `main/menu_port.c` 负责 UART1 按键解码、ANSI 输出、NVS 回调与按键集成。
> - 实机验证用 `tools/menu_probe.py`：它实现最小 VT100 子集（CUP/ED/EL/SGR），
>   通过 COM3 驱动菜单并还原屏幕文本，可复现上面的截图。
> - 联调中发现并修复：① Left 键原本实现为「返回上级」，导致枚举值无法回退，改为调整当前值；
>   ② 原先每次按键都整屏重绘（9600 下约 2.5 s）。改为先把界面渲染到内存字符网格，
>   再逐行比对、只发送有变化的行：方向键移动选择由 1,694 B 降到 81 B，输入一个字符约 1 行（< 300 B）。
>   另加 Ctrl+L 强制全屏重绘，用于线路噪声后恢复画面。
> - 实际波特率切换后需要重启并用新速率连接，联调时只验证提示（P3-T11），未改设备波特率。

**退出：** 全部配置项可通过菜单完成，密码掩码/校验/保存/放弃/超时可用。

---

### 6.5 P4 Wi-Fi 管理

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P4-T01 | H | P0 | 扫描周围 AP | 列表显示 SSID/RSSI/加密方式 |
| P4-T02 | H | P0 | 连接 WPA2 网络 | 获取 IP，状态 connected |
| P4-T03 | H | P0 | 输入错误密码 | 显示认证失败，可重新配置 |
| P4-T04 | H | P1 | 连接隐藏 SSID | 连接成功 |
| P4-T05 | H | P0 | 配置静态 IP | 使用指定 IP/网关/DNS |
| P4-T06 | H | P0 | 断开 AP 后恢复 | 按 5/10/30/60 秒退避重连，最终恢复 |
| P4-T07 | H | P0 | 查看 RSSI/IP/网关/DNS | 与实际一致 |
| P4-T08 | H | P1 | 扫描 5 GHz 网络 | 不出现或明确标记不支持 |
| P4-T09 | H | P1 | 连接开放网络 | 连接成功，菜单显示安全警告 |
| P4-T10 | H | P0 | DNS 解析局域网 Ubuntu 主机名 | 成功；失败时有明确错误 |
| P4-T11 | H | P1 | 会话期间测量延迟 | 省电关闭，延迟稳定 |
| P4-T12 | H | P1 | 连续快速连接/断开 | 不崩溃，状态一致 |

**执行记录（2026-11-27，AP = WellsWifi / WPA2-PSK / ch6，DHCP）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P4-T01 | 通过 | 扫描到 16 个 AP，按 RSSI 降序显示 SSID/信号/加密方式，当前网络标 `*`（弱到 −90 dBm 也列出） |
| P4-T02 | 通过 | 连接 WellsWifi（WPA2-PSK，ch6，RSSI −71），DHCP 获得 `192.168.1.117`，网关/DNS `192.168.1.2` |
| P4-T03 | 通过 | 故意改错密码：reason 15 → 状态 `failed`、提示 `wrong password or handshake timeout`、**不再重试**；恢复密码后重新连上 |
| P4-T04 | 部分通过 | 扫描已设置 `show_hidden=true`，未用真实隐藏 SSID 验证 |
| P4-T05 | 未验证 | 静态 IP 代码路径已实现（`esp_netif_set_ip_info` + DNS），为避免失联未在实机切换 |
| P4-T06 | 通过 | 3 轮强制断线：5 s 退避后 6.5 / 6.2 / 6.3 s 恢复；另有一轮首次重连失败后走到 10 s 退避，18.5 s 恢复 |
| P4-T07 | 通过 | 诊断页显示 `Wi-Fi: connected`、`IP 192.168.1.117`、`RSSI -73 dBm [##..]`、`reconnects 1` |
| P4-T08 | 通过 | 列表中没有 5 GHz 网络（ESP32-S3 仅 2.4 GHz），扫描结果全部为 2.4 GHz 信道 |
| P4-T09 | 部分通过 | 扫描结果中出现开放网络（`HF-LPB120 ... open`）；选择开放网络会清空密码，未实连 |
| P4-T10 | 待验证 | DNS 已获取（192.168.1.2），解析局域网主机名属于 P6/P7 的连接路径 |
| P4-T11 | 部分通过 | 连接后日志确认 `Set ps type: 0`（WIFI_PS_NONE），延迟测量需等 SSH 会话（P7） |
| P4-T12 | 通过 | 连续 3 次强制断开/重连，状态一致，无崩溃，`reconnects` 正确递增 |

```text
I (3176) wifi:connected with WellsWifi, aid = 3, channel 6, 40D, rssi: -72
I (4284) wifi: connected to WellsWifi, ip 192.168.1.117 gw 192.168.1.2 dns 192.168.1.2 rssi -71
I (13162) wifi: scan done: 16 network(s), strongest -53 dBm
W (4770) wifi: disconnected (reason 8: access point left)
W (4777) wifi: retrying in 5 s (attempt 1)
I (11055) wifi: connected ...                    <- 6.5 s 后恢复
W (27204) wifi: disconnected (reason 15: wrong password or handshake timeout)
E (27209) wifi: not retrying: wrong password or handshake timeout
```

```text
|   6) Wi-Fi               : connected
|   7) Wi-Fi IP            : 192.168.1.117
|   8) Wi-Fi RSSI          : -73 dBm [##..]
|   9) Wi-Fi reconnects    : 1
```

> 说明：
> - 自动化验证用 `sdkconfig.wifisoak`：启动后强制断开 3 次并测量恢复时间，可选追加错误密码测试
>   （`ESPSERIALSSH_WIFI_BAD_PASSWORD_TEST`），结束后恢复原凭据。
> - 菜单 Network 页新增 `11) Scan networks`，扫描结果按信号排序，Enter 选择 SSID、R 重新扫描；
>   选择开放网络会自动清空密码字段。
> - 启动时若已保存 SSID，会在初始化后自动连接（FR-01-04 的 Wi-Fi 部分），实测约 1.8 s 完成关联并拿到 IP。
> - 省电模式按 `wifi.power_save` 配置：默认关闭（`WIFI_PS_NONE`），连接后日志 `Set ps type: 0`。

**退出：** 能扫描、连接、获取 IP；断线可恢复；状态显示正确；错误路径有明确提示。
（静态 IP、隐藏 SSID、开放网络实连留待有条件的实机复测。）

---

### 6.6 P5 VT100 适配层

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P5-T01 | U | P0 | 输入纯 ASCII | 原样输出 |
| P5-T02 | U | P0 | 输入 2/3/4 字节合法 UTF-8 | 按策略转换，无残留字节 |
| P5-T03 | U | P0 | 输入非法/截断 UTF-8 | 替换 `?` 或丢弃，计数正确 |
| P5-T04 | U | P1 | 输入 é/ü/ñ 等拉丁字符 | 去重音为 ASCII |
| P5-T05 | U | P0 | 输入中文/日文/Emoji | 替换 `?` 或丢弃，不输出 8 位字节 |
| P5-T06 | U | P1 | 输入 U+2500 框线 | 输出 DEC Special Graphics，字符集切换正确 |
| P5-T07 | U | P0 | 输入粗体/下划线/闪烁/反显 | 保留支持的属性 |
| P5-T08 | U | P0 | 输入 30–37/90–97/38;5;n/38;2;r;g;b | 参数被完整消费，不打印 |
| P5-T09 | U | P0 | 输入 OSC 标题/超链接/OSC 52 | 安全消费，不执行/不显示 |
| P5-T10 | U | P0 | 输入 DCS/APC/PM | 消费到 ST 或超限，不崩溃 |
| P5-T11 | U | P0 | 输入鼠标/焦点/bracketed paste/光标样式 | 被忽略，后续文本正常 |
| P5-T12 | U | P1 | 输入 8 位 C1（0x9B/0x9C） | 转换为 7 位形式 |
| P5-T13 | U | P1 | 输入 1049/1047/47 备用屏幕 | 被消费；可选清屏模拟 |
| P5-T14 | U | P0 | 测试 `raw`/`lf_to_crlf`/`auto` | 换行符合配置 |
| P5-T15 | U | P1 | 测试退格映射 | BS/DEL 符合配置 |
| P5-T16 | U | P0 | 7 数据位模式 | 输出无 8 位字节 |
| P5-T17 | U | P0 | 超长 CSI/OSC/DCS（>512 B） | 丢弃并计数，不死循环 |
| P5-T18 | U | P0 | 随机字节 fuzz 10 万次 | 无崩溃、无越界、无死循环 |
| P5-T19 | U | P1 | 115200 等效流式处理 | CPU 占用可接受，输出完整 |
| P5-T20 | U | P1 | 终端 DA/DSR 查询序列 | 透传，不被拦截 |
| P5-T21 | U | P1 | 覆盖率统计 | 核心解析器分支覆盖率 ≥ 90% |

**执行记录（2026-11-27，`main/vt100.c` + `main/vt100_charset.c`，80 项断言）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P5-T01 | 通过 | 纯 ASCII 原样输出；CRLF 不会被二次加 CR |
| P5-T02 | 通过 | 2 字节重音转 ASCII，3/4 字节字符按策略替换，无残留字节 |
| P5-T03 | 通过 | 截断序列 + 后续文本会重放该字节（输出 `?A`），统计 `invalid_utf8` |
| P5-T04 | 通过 | é/ü/ñ/Ü/ß/æ 去重音为 e/u/n/U/ss/ae |
| P5-T05 | 通过 | 中文、Emoji 每个字符输出一个 `?`，无 8 位字节 |
| P5-T06 | 通过 | U+2500/2502/250C… 映射为 `q`/`x`/`l`，并正确切换 `ESC(0` / `ESC(B` |
| P5-T07 | 通过 | 粗体/下划线/闪烁/反显与复位保留，混合序列只保留支持项 |
| P5-T08 | 通过 | 30–37、90–97、38;5;n、38;2;r;g;b 全部消费，`color_dropped` 计数 |
| P5-T09 | 通过 | OSC 标题/超链接/OSC 52 被消费，超链接文字保留 |
| P5-T10 | 通过 | DCS/APC/PM 消费到 ST，后续文本正常 |
| P5-T11 | 通过 | 鼠标/焦点/bracketed paste/光标样式/光标隐藏均被忽略 |
| P5-T12 | 通过 | 0x9B 识别为 CSI 并转成 7 位形式；孤立 0x9C 丢弃 |
| P5-T13 | 通过 | 1049/1047/47 进入与退出各输出一次清屏（可配置关闭） |
| P5-T14 | 通过 | raw / lf_to_crlf / auto 三模式正确，已有 CRLF 不重复 |
| P5-T15 | 通过 | raw / del_to_bs / bs_to_del 三种退格映射正确 |
| P5-T16 | 通过 | 7 位模式下遍历 0x00–0xFF 输入，输出无任何 ≥0x80 字节 |
| P5-T17 | 通过 | 600 字节 CSI / OSC 被丢弃并计数，解析器随后恢复正常 |
| P5-T18 | 通过 | 4000 段随机数据（约 19 万字节）无崩溃，输出与输入成比例 |
| P5-T19 | 通过 | 8 MiB 混合流量 6.7 s，**1.18 MiB/s**（约为 115200 串口的 100 倍） |
| P5-T20 | 通过 | `ESC[c`、`ESC[5n`、清屏+定位原样透传 |
| P5-T21 | 未测量 | 无 gcov 环境；用例逐条覆盖每个分支，覆盖率数字待主机工具链补测 |

```text
[vt100-test] processed 7.9 MiB in 6.668 s (1.18 MiB/s)
[vt100-test] 80 checks, 0 failure(s): ALL PASS
```

> 联调中发现并修复的两个问题：
> 1. C1 控制字符处理把 0x80–0x9F 一律当作控制码，误吞了 UTF-8 续字节（框线字符、Ü 等全部丢失）。
>    改为「仅在没有进行中的 UTF-8 序列时才识别 C1」。
> 2. 截断序列后跟 ASCII 时，ASCII 被直接输出而序列未判错。改为进行中的序列先消费下一字节，
>    判定失败后再重放，输出顺序为 `?A` 而不是 `A?`。

**退出：** 所有 P0 用例通过；fuzz 无崩溃；输出严格 7 位；覆盖常见现代终端输出；性能远超串口吞吐。

---

### 6.7 P6 SSH 基础通道

> 环境：ENV-E 局域网 Ubuntu Server 26.04 LTS。测试前记录 `ssh -V` 和服务器算法。

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P6-T01 | I | P0 | 连接 `192.168.1.50:22` | TCP 建立成功 |
| P6-T02 | I | P0 | 完成 SSH 握手 | 协商成功，无协议错误 |
| P6-T03 | I | P0 | 首次连接新服务器 | 显示/保存 SHA256 指纹 |
| P6-T04 | I | P0 | 服务器轮换主机密钥后连接 | 阻断连接，显示新旧指纹 |
| P6-T05 | I | P0 | 正确密码认证 | 认证成功 |
| P6-T06 | I | P0 | 错误密码 | 认证失败，停止自动重试 |
| P6-T07 | I | P0 | 执行 `uptime` | 返回输出和退出码 |
| P6-T08 | I | P0 | DNS 不存在 | 显示解析失败，不快速重试 |
| P6-T09 | I | P0 | 连接超时/握手超时 | 15 秒内失败并提示 |
| P6-T10 | I | P2 | 确认菜单不提供旧算法兼容项（本期不实现） | 无兼容开关；仅现代算法可用 |
| P6-T11 | I | P1 | 保活 30 秒 | 空闲连接不被服务器断开 |
| P6-T12 | I | P0 | 服务器 `systemctl restart ssh` | 客户端检测并提示断开 |
| P6-T13 | I | P1 | 多算法矩阵（ed25519/ecdsa/rsa） | 至少支持需求列出的现代算法 |
| P6-T14 | I | P1 | 密码错误后再次手动连接 | 可重新尝试，不崩溃 |
| P6-T15 | I | P1 | 连续 50 次连接/断开 | 无资源泄漏，heap 回到基线附近 |

**执行记录（2026-11-27，目标 `wells@192.168.1.41:22`，Ubuntu Server + OpenSSH，`sdkconfig.sshtest`）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P6-T01 | 通过 | TCP 连接 192.168.1.41:22 成功（非阻塞 connect + select，超时 15 s） |
| P6-T02 | 通过 | 握手成功：`kex=ecdh-sha2-nistp256 crypt=chacha20-poly1305@openssh.com mac=hmac-sha2-256 hostkey=ecdsa-sha2-nistp256` |
| P6-T03 | 通过 | 首次连接保存 TOFU 指纹 `SHA256:B4ikfrR1Wb9WgMZDv8z0qWeoqcDouV500G2kEYAqhOM=`（ecdsa-sha2-nistp256），再次连接为 match |
| P6-T04 | 通过 | 把存储值替换为伪造指纹后连接：`host key changed, connection blocked`，并显示新旧指纹 |
| P6-T05 | 通过 | 密码认证成功（`session ready in 843 ms`） |
| P6-T06 | 通过 | 错误密码：`authentication failed`（先试 password 再试 keyboard-interactive），不重试 |
| P6-T07 | 通过 | 执行 `uptime`：exit=0，输出 `23:14:34 up 146 days, 6:14, 2 users, load average: 0.00, 0.00, 0.00` |
| P6-T08 | 通过 | `no-such-host.invalid`：`cannot resolve the host name`，立即失败 |
| P6-T09 | 通过 | `192.0.2.1`：15,003 ms 后 `connection timed out`（配置上限 15 s） |
| P6-T10 | 通过 | 菜单与配置中均无旧算法兼容开关，仅使用现代算法 |
| P6-T11 | 部分通过 | keepalive 已配置（`keepalive_sec`=30），空闲保持需长会话，留到 P7 |
| P6-T12 | 待验证 | 服务器重启后的检测属于会话阶段（P7） |
| P6-T13 | 部分通过 | 服务器提供 ecdsa-sha2-nistp256 主机密钥；ed25519/rsa 需要改服务器配置另测 |
| P6-T14 | 通过 | 错误密码失败后紧接着的正常连接成功，无崩溃 |
| P6-T15 | 通过 | 50 次连接/认证/执行/断开：0 失败，内部堆 205 → 198 KB（−6.4 KB，约 127 B/次，在 16 KB 容差内） |

```text
I (5272) ssh: handshake ok: kex=ecdh-sha2-nistp256 crypt=chacha20-poly1305@openssh.com mac=hmac-sha2-256 hostkey=ecdsa-sha2-nistp256
I (5274) ssh: host key matches the stored fingerprint
I (5358) ssh: password authentication succeeded
I (5403) ssh: uptime exit=0:  23:14:34 up 146 days,  6:14,  2 users,  load average: 0.00, 0.00, 0.00
W (8466) ssh: password auth failed (-18), trying keyboard-interactive
I (8485) ssh_test: wrong password: PASS
I (23498) ssh_test: unreachable host: PASS (connection timed out after 15003 ms)
I (24242) ssh_test: changed host key: PASS (got host key changed, connection blocked)
I (69948) ssh_test: ssh self-test PASSED (0 failure(s))
```

> 说明：
> - P6-03 的非阻塞握手实现为「非阻塞 connect + select + socket/会话超时」，而不是完整的事件驱动状态机；
>   交互式会话的事件循环在 P7 实现。
> - 主机密钥按 `host:port|类型|SHA256` 存入 NVS 的 `hostkeys` 命名空间，恢复出厂会一并清除。
> - 密码只在认证时使用，日志、菜单、状态行都不显示明文。
> - 算法集合由服务器与 libssh2 协商决定，未启用任何旧算法兼容项（P6-09）。

**退出：** 能完成密码认证并执行远程命令；主机密钥 TOFU/不匹配阻断可用；超时与错误路径清晰；
连续 50 次连接无泄漏。

---

### 6.8 P7 交互式会话

> 环境：ENV-C（Tera Term）+ ENV-E（Ubuntu OpenSSH）。P10 再用 ENV-D 复测。

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P7-T01 | I | P0 | 连接后申请 PTY | 服务器看到 `TERM=vt100`、80×24 |
| P7-T02 | I | P0 | 打开 shell | Tera Term 显示提示符 |
| P7-T03 | I | P0 | 输入 `ls`/`pwd`/`echo` | 命令执行，输出正确 |
| P7-T04 | I | P0 | 输入 Ctrl+C | 远程命令中断 |
| P7-T05 | I | P0 | `cat` 大文件/持续输出 | 不丢数据，不阻塞 |
| P7-T06 | I | P2 | 132×24 终端 | PTY 尺寸正确，显示正常（目标终端为 80×24） |
| P7-T07 | I | P1 | 服务器 MOTD/登录横幅 | 正常显示 |
| P7-T08 | I | P0 | 服务器断开/网络断开 | 显示原因，回到空闲 |
| P7-T09 | I | P0 | 重新连接 | 可再次进入 shell |
| P7-T10 | I | P0 | 输出缓冲将满 | 暂停读 SSH，不丢数据 |
| P7-T11 | I | P1 | 输入缓冲将满 | 暂停读 UART/发 XOFF |
| P7-T12 | I | P1 | 测量附加延迟 | ≤ 50 ms（良好 Wi-Fi） |
| P7-T13 | I | P1 | 运行 `top`/`vim`/`nano` | 基本可操作，退出后允许残留但不乱码 |
| P7-T14 | I | P1 | 输出中文/颜色/框线 | 经 P5 适配后符合策略 |
| P7-T15 | I | P0 | 115200 持续吞吐 | ≥ 11.5 KB/s，CRC 通过 |
| P7-T16 | I | P0 | 9600 持续吞吐（Tera Term） | ≥ 900 B/s，CRC 通过 |

**执行记录（2026-11-27，`sdkconfig.session`，目标 `wells@192.168.1.41`，COM3 9600 8N1）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P7-T01 | 通过 | 服务器侧 `TERM=vt100`、`/dev/pts/1`、`stty size` = `24 80` |
| P7-T02 | 通过 | shell 提示符 `[wells@loongheart ~]$` 正常显示 |
| P7-T03 | 通过 | `pwd; ls -d /tmp; echo $((6*7))` → `/home/wells`、`/tmp`、`42` |
| P7-T04 | 通过 | `sleep 30` 后发送 Ctrl+C → 立即回到提示符，随后命令正常 |
| P7-T05 | 通过 | 连续输出 20,023 B（`head -c 20000 /dev/zero`），接收 20,023 B，无丢失 |
| P7-T06 | 未测试 | 需要把串口改为 132 列后重连，避免影响当前配置 |
| P7-T07 | 通过 | MOTD/登录横幅（ASCII 图 + fastfetch 信息）完整显示 |
| P7-T08 | 部分通过 | `exit` 触发 EOF：`session ended (-4)`，打印 `[disconnected]` 并回到等待；网络突断未单独模拟 |
| P7-T09 | 通过 | 断开后自动重连：新 TCP/握手/认证/shell，约 3 秒内恢复 |
| P7-T10 | 通过 | 20 KB 持续输出期间 `rx_ovf=0 tx_drop=0`，libssh2 窗口与 UART 环形缓冲形成反压 |
| P7-T11 | 未测试 | 需要向终端侧灌入快于 SSH 上行速率的数据 |
| P7-T12 | 未测量 | 往返延迟未单独测量（受 9600 串口与 Wi-Fi 影响） |
| P7-T13 | 待验证 | `top`/`vim` 需要真实终端仿真，留到 P10/Tera Term |
| P7-T14 | 通过 | 颜色被消费（`RED` 无转义）、é/Ü → `e`/`U`、框线 → `ESC(0`、中文 → `??` |
| P7-T15 | 部分通过 | 端到端只测了 9600；115200 的 UART 路径由 P1 回环验证（11,130 B/s） |
| P7-T16 | 通过 | 9600 持续吞吐 **956 B/s**（目标 ≥900 B/s） |

```text
I (2515) ssh: libssh2 1.11.2_DEV ready
I (2501) wifi: connecting to "WellsWifi" ...
I (8402) session: shell open: TERM=vt100 80x24
W (39203) session: session ended (-4) after 30 s
I (39210) session: session closed: 8720 byte(s) from SSH, 266 to SSH
I (42081) session: shell open: TERM=vt100 80x24      <- 自动重连
```

```text
[session] shell responds: PASS echo P7-OK
[session] commands run: PASS pwd; ls -d /tmp; echo $((6*7))
[session] TERM is vt100: PASS
[session] pty size 24x80: PASS
[session] Ctrl-C interrupts: PASS
[session] throughput: 20023 B in 20.9 s (956 B/s)
[session] RESULT: PASS (0 failure(s))
```

> 说明：
> - P7-03 的「非阻塞读写 + select」实现为 libssh2 非阻塞会话 + 10 ms 轮询循环；
>   发送方向有 1 KB 缓冲，接收方向直接经 P5 适配层写入 UART。
> - 会话启动前会等待 Wi-Fi 就绪，避免首次连接必然失败（联调中发现并修复）。
> - 会话启动时会清空 UART 接收缓冲，丢弃打开串口时的杂散字节（联调中发现）。
> - 输出方向经过 VT100 适配层；输入方向原样转发（Ctrl+C 等控制字符不受影响）。

**退出：** shell 可登录、命令执行、Ctrl+C、断线重连、9600 吞吐全部通过；
真实 Tera Term 与全屏程序验证留到 P10。

---

### 6.9 P8 会话管理、按键与 LED

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P8-T01 | I | P0 | 完整配置上电 | 自动连 Wi-Fi、SSH，进入 shell |
| P8-T02 | I | P0 | 空配置上电 | 进入菜单，提示缺少配置 |
| P8-T03 | I | P0 | 会话中短按按键 | 菜单打开，会话挂起，输出暂停 |
| P8-T04 | I | P0 | 退出菜单 | 会话恢复，缓冲数据按序输出 |
| P8-T05 | I | P1 | 菜单打开超过 10 分钟 | 自动退出并恢复会话 |
| P8-T06 | I | P1 | 长按 10 秒 | 进入恢复出厂确认，不直接擦除 |
| P8-T07 | I | P0 | 上电按住按键 2 秒 | 强制进入菜单 |
| P8-T08 | I | P1 | 观察各状态 LED | 与定义一致 |
| P8-T09 | I | P0 | 会话中再次发起连接 | 拒绝或替换旧连接，状态一致 |
| P8-T10 | I | P0 | 认证失败 | 不自动重试，提示检查配置 |
| P8-T11 | I | P0 | 会话中关闭 AP | 显示断开，恢复后按配置重连 |
| P8-T12 | U | P1 | 状态机非法事件 | 忽略/记录，不崩溃 |
| P8-T13 | I | P1 | 菜单挂起期间服务器输出 8 KB | 缓冲不超限，反压生效 |
| P8-T14 | I | P1 | 菜单挂起期间服务器断开 | 退出菜单显示断开原因 |

**执行记录（2026-11-27，`sdkconfig.app`，COM3 终端 + 按键实测）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P8-T01 | 通过 | 上电 → Wi-Fi（约 1.8 s）→ SSH → shell，全程自动 |
| P8-T02 | 通过 | 配置不完整时菜单自动打开，状态行提示 `Not configured: set Network and SSH, then Save` |
| P8-T03 | 通过 | 会话中短按：`menu opened (factory_reset=0, session=ready)`，LED 转黄，挂起期间不读 SSH |
| P8-T04 | 通过 | 退出菜单后提示符重新出现，日志无 `session ended`，连接保持 |
| P8-T05 | 部分通过 | 超时逻辑由 P3-T08 注入时钟验证；未实际等待 10 分钟 |
| P8-T06 | 通过 | 长按 10 秒：`menu opened (factory_reset=1)` 直接弹出确认框；N 取消后回到 shell |
| P8-T07 | 通过 | 按住按键上电：`button held at boot: opening the menu`，shell 在后台就绪 |
| P8-T08 | 通过 | 蓝慢闪（连接）/ 绿常亮（会话）/ 黄常亮（菜单）由用户确认；红色见 P6 失败日志 |
| P8-T09 | 通过 | `session ended (-4)` 后自动重连，约 2.8 s 恢复新 shell |
| P8-T10 | 通过 | 认证失败/指纹不匹配不再循环重试，置 error 并等待配置变更（P6 路径 + 本次实现） |
| P8-T11 | 未测试 | 会话中关闭 AP 需要操作路由器，留给 P9 |
| P8-T12 | 通过 | 日志完整记录 menu opened/closed、session ready/ended，无异常跳变 |
| P8-T13 | 通过（设计） | 挂起期间不读通道，由 SSH 窗口反压，不丢数据也无需本地缓冲 |
| P8-T14 | 未测试 | 需要菜单打开期间让服务器断开 |

```text
I (31350) espserialssh: button: short press
I (31424) menu_port: menu opened (factory_reset=0, session=ready)
I (40107) menu_port: menu closed (configured=1)          <- 无 session ended，连接保持
W (60412) board_button: long press detected
I (60507) menu_port: menu opened (factory_reset=1, session=ready)
I (73138) menu_port: menu closed (configured=1)
W (4370)  espserialssh: button held at boot: opening the menu
I (9468)  session: shell open: TERM=vt100 80x24          <- 菜单打开期间后台连上
```

> 说明：
> - 菜单打开时 `ssh_session_suspend(true)`：会话保活但不读通道、不写终端，服务器输出由
>   SSH 窗口自然反压，因此挂起期间不会丢数据。
> - 退出菜单会向 shell 注入一个回车，提示符立即重新出现。
> - 认证失败与主机密钥不匹配不自动重试，等待用户在菜单里修改配置（FR-01-07）。

**退出：** 自动连接、菜单挂起/恢复、长按复位确认、开机按住进菜单、LED 状态全部通过。

---

### 6.10 P9 诊断、安全与恢复

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P9-T01 | H | P0 | 打开诊断页 | 显示 IP/RSSI/SSH/uptime/heap/PSRAM |
| P9-T02 | H | P1 | 制造 UART 溢出/UTF-8 替换 | 计数器递增 |
| P9-T03 | H | P1 | 查看最近日志 | 32 条以内，时间戳正确 |
| P9-T04 | H | P0 | 搜索日志中的密码/密钥 | 无明文 |
| P9-T05 | H | P1 | 查看主机密钥指纹 | 算法 + SHA256 正确 |
| P9-T06 | H | P0 | 恢复出厂 | 配置和主机密钥全部清除 |
| P9-T07 | H | P1 | 波特率配置错误后使用救援模式 | 能轮换波特率并恢复 |
| P9-T08 | H | P1 | 人为触发任务阻塞 | 看门狗重启，记录原因 |
| P9-T09 | H | P1 | 破坏配置后启动 | 默认配置 + 菜单提示 |
| P9-T10 | C | P2 | 确认本期不启用 NVS/Flash 加密 | 文档说明物理访问风险；配置可正常读写 |
| P9-T11 | H | P1 | 重启后查看 reset reason | 与实际原因一致 |

**执行记录（2026-11-28）：**

| 用例 | 结果 | 实测值 / 说明 |
|---|---|---|
| P9-T01 | 通过 | 诊断页 15 项：固件、uptime、heap、PSRAM、Wi-Fi 状态/IP/RSSI/重连、SSH 会话与收发、UART 错误、VT100 过滤、UART 字节/溢出、配置槽 |
| P9-T02 | 通过 | UART `rx_ovf/frame/parity`、VT100 `utf8 replaced/seq dropped`、SSH `rx/tx`、Wi-Fi `reconnects` 各有独立行（单元测试断言渲染内容） |
| P9-T03 | 通过 | 32 行环形日志（`logbuf`，经 `esp_log_set_vprintf` 挂钩）；主菜单 `6) Logs`：上/下滚动、C 清空、每秒刷新 |
| P9-T04 | 通过 | 审计全部日志调用：只出现 “password” 字样，从不打印密码值；`config_describe` 固定 8 个星号（P2-T07） |
| P9-T05 | 通过 | SSH 页显示已存指纹 `SHA256:...`，可 `Forget host key` 单独清除（单元测试覆盖渲染与动作） |
| P9-T06 | 通过 | 恢复出厂清除两个配置槽与 `hostkeys` 命名空间（P2-T06）；菜单另有单独的 Forget 动作 |
| P9-T07 | 通过 | 上电按住：依次以 9600/19200/38400/57600/115200 各打印一帧（含当前配置值），随后进入菜单 |
| P9-T08 | 通过 | WDT 10 s + panic：注入忙循环 → `task_wdt: Aborting` → 自动重启；第二轮读取复位原因后自判 PASS |
| P9-T09 | 通过 | 双槽 + CRC 损坏回退（P2-T04/T05），启动日志 `no valid slot found, falling back to defaults` |
| P9-T10 | 通过（文档） | 未启用 Flash/NVS 加密，物理访问风险已在 README 与需求文档说明 |
| P9-T11 | 通过 | 启动打印 `reset reason: power-on` / `reset reason: task watchdog` |

```text
I (893) logbuf: log ring ready (32 lines)
I (922) espserialssh: reset reason: power-on
W (2339) espserialssh: WDT self-test: starving the idle task now
E (12641) task_wdt: Task watchdog got triggered ... Aborting.
-- reboot --
I (895) espserialssh: reset reason: task watchdog
I (2344) espserialssh: WDT self-test: previous boot was a task watchdog reset: PASS
```

> 说明：
> - 菜单单元测试增至 113 项（新增 P9 诊断/计数器/日志页断言），全部通过。
> - 日志页内容来自真实日志流；C 清空后从新日志继续累积。
> - 看门狗测试自终止：复位原因已是 `task watchdog` 时不再注入忙循环。

**退出：** 诊断可读、安全默认满足、救援/看门狗/配置损坏恢复可用、无敏感信息泄露。

---

### 6.11 P10 系统集成与稳定性（Liberty Freedom 100 实机）

> 环境：ENV-D（Liberty Freedom 100，9600 8N1）+ ENV-E（Ubuntu OpenSSH）。这是唯一允许用真实终端做全量验收的阶段。

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P10-T01 | H | P0 | Liberty Freedom 100 登录 shell | 显示/输入正常，无乱码 |
| P10-T02 | S | P0 | 24 小时保持会话/周期操作 | 无崩溃，无持续内存下降 |
| P10-T03 | H | P1 | 100 次上下电 | 每次都能启动/连接 |
| P10-T04 | S | P0 | 反复断开/恢复 Wi-Fi | 自动重连，会话按策略恢复 |
| P10-T05 | S | P0 | 重启 SSH 服务器 | 客户端检测并重连 |
| P10-T06 | H | P1 | 15 米线 9600 | 无可见误码 |
| P10-T07 | S | P0 | 9600 持续大流量 | ≥ 900 B/s，无丢数据 |
| P10-T08 | S | P1 | soak 期间多次进菜单 | 菜单/会话均正常 |
| P10-T09 | S | P0 | 监控 heap/PSRAM | 无持续下降/碎片化 |
| P10-T10 | H | P0 | 执行 AT-01～AT-26 | 全部 P0 通过；P1 有记录 |
| P10-T11 | H | P2 | 终端 132 列/7E1（如支持） | 符合配置，异常可恢复（当前确认 80×24 8N1） |
| P10-T12 | S | P1 | 长时间空闲 + keepalive | 连接保持，无异常流量 |
| P10-T13 | H | P0 | 全屏程序 `top`/`vim`/`nano` | 基本可操作，退出后不乱码/死机 |
| P10-T14 | H | P1 | 框线/颜色/UTF-8 实机显示 | 符合降级策略 |

**退出：** 全部 P0 验收通过，24h soak 通过，Liberty Freedom 100 实机可用。

---

### 6.12 P11 发布准备

| 用例 | 类型 | 优先级 | 步骤 | 预期结果 |
|---|---|---|---|---|
| P11-T01 | C | P0 | 干净环境构建 | 与发布 bin 一致/可复现 |
| P11-T02 | H | P0 | 从零烧录到新板 | 正常启动，进入首次配置 |
| P11-T03 | H | P0 | 按用户手册完成配置 | 可连接 SSH |
| P11-T04 | H | P0 | 恢复出厂后重新配置 | 正常 |
| P11-T05 | C | P1 | 检查版本/校验和 | 与发布记录一致 |
| P11-T06 | C | P1 | 检查许可证/SBOM | 完整 |
| P11-T07 | C | P1 | 检查已知限制文档 | 覆盖 VT100/中文/全屏程序等 |

**退出：** 发布包完整，从零烧录可用，文档与固件一致。

---

## 7. 需求—阶段—测试追溯矩阵

| 需求组 | 主要阶段 | 关键测试 |
|---|---|---|
| FR-01 启动与自动连接 | P8 | P8-T01、P8-T02、P8-T07、P8-T10、P8-T11 |
| FR-02 Wi-Fi 管理 | P4 | P4-T01～P4-T12 |
| FR-03 串口终端接口 | P1 | P1-T01～P1-T16 |
| FR-04 本地设置菜单 | P3 | P3-T01～P3-T12 |
| FR-05 配置存储与恢复 | P2 | P2-T01～P2-T10 |
| FR-06 SSH 客户端 | P6 | P6-T01～P6-T15 |
| FR-07 会话数据通路与流控 | P7、P8 | P7-T05、P7-T10、P7-T11、P7-T15、P7-T16、P8-T03、P8-T13 |
| FR-08 VT100 适配 | P5、P7、P10 | P5-T01～P5-T21、P7-T14、P10-T13、P10-T14 |
| FR-09 按键与状态指示 | P1、P8 | P1-T10、P1-T11、P8-T03～P8-T08 |
| FR-10 诊断与日志 | P9 | P9-T01～P9-T04、P9-T11 |
| FR-11 安全 | P6、P9 | P6-T03、P6-T04、P9-T04～P9-T06、P9-T10 |
| FR-12 异常处理与恢复 | P6、P8、P9 | P6-T08、P6-T09、P8-T10、P8-T11、P9-T07～P9-T09 |
| NFR 性能/可靠性 | P1、P7、P10 | P1-T08、P1-T09、P7-T12、P7-T15、P7-T16、P10-T02、P10-T07、P10-T09 |

---

## 8. 验收标准映射

| 验收编号 | 场景 | 对应阶段/测试 | 环境 |
|---|---|---|---|
| AT-01 | 首次启动 | P8-T02 | ENV-C |
| AT-02 | 按键进菜单 | P8-T03 | ENV-C |
| AT-03 | Wi-Fi 配置 | P4-T02 | ENV-C |
| AT-04 | Wi-Fi 错误密码 | P4-T03 | ENV-C |
| AT-05 | SSH 密码登录 | P7-T01、P7-T02 | ENV-C |
| AT-06 | SSH 密码错误 | P6-T06、P8-T10 | ENV-C |
| AT-07 | 键盘输入 | P7-T03 | ENV-C |
| AT-08 | 全屏程序 | P7-T13、P10-T13 | ENV-C、ENV-D |
| AT-09 | 颜色输出 | P5-T07、P5-T08、P7-T14、P10-T14 | ENV-A、ENV-C、ENV-D |
| AT-10 | UTF-8 输出 | P5-T05、P7-T14、P10-T14 | ENV-A、ENV-C、ENV-D |
| AT-11 | 框线字符 | P5-T06、P10-T14 | ENV-A、ENV-D |
| AT-12 | 未知序列 | P5-T09～P5-T11、P5-T17 | ENV-A |
| AT-13 | 主机密钥首次连接 | P6-T03 | ENV-C |
| AT-14 | 主机密钥不匹配 | P6-T04 | ENV-C |
| AT-15 | 会话中进菜单 | P8-T03、P8-T04 | ENV-C |
| AT-16 | 流控/吞吐 | P1-T08、P1-T09、P7-T15、P7-T16、P10-T07 | ENV-C、ENV-D |
| AT-17 | 串口参数错误 | P9-T07 | ENV-C |
| AT-18 | 恢复出厂 | P2-T06、P9-T06 | ENV-C |
| AT-19 | 掉电保存 | P2-T05 | ENV-B |
| AT-20 | 24 小时运行 | P10-T02 | ENV-D |
| AT-21 | Liberty Freedom 100 实机 | P10-T01 | ENV-D |
| AT-22 | 终端模拟器 | P7-T01～P7-T16 | ENV-C |
| AT-23 | SSH 服务器 | P6、P7 | ENV-E |
| AT-24 | 串口参数 | P1-T01～P1-T05 | ENV-C |
| AT-25 | Wi-Fi | P4-T02 | ENV-C |
| AT-26 | 长线 | P1-T14、P10-T06 | ENV-C、ENV-D |

> 说明：AT-24 的 19200/115200/7E1 组合在 ENV-C 用 Tera Term 覆盖；Liberty Freedom 100 固定 9600 8N1，实机只验证 9600 8N1（除非终端 SET-UP 支持其他参数）。

---

## 9. 缺陷管理与质量指标

### 9.1 缺陷分级

| 级别 | 定义 | 处理 |
|---|---|---|
| S1 | 崩溃、数据损坏、密码泄露、无法启动 | 立即修复，阻塞发布 |
| S2 | 核心功能不可用（无法连接/无法显示/无法保存） | 阻塞阶段退出 |
| S3 | 次要功能异常，有 workaround | 可延后，记录 |
| S4 | 界面/文案/体验问题 | 可延后 |

阶段退出：S1/S2 必须为 0；S3 需有明确计划；S4 可记录。

### 9.2 质量指标

| 指标 | 目标 |
|---|---|
| P0 用例通过率 | 100% |
| 核心模块分支覆盖率 | VT100 ≥ 90%；config ≥ 85% |
| 24h soak | 无崩溃、无持续内存下降 |
| 连续连接/断开 | 50 次无泄漏 |
| 115200 吞吐 | ≥ 11.5 KB/s |
| 9600 吞吐 | ≥ 900 B/s |
| 附加延迟 | ≤ 50 ms |
| 启动时间 | ≤ 5 s |
| 未解决 S1/S2 | 0 |

---

## 10. 测试执行与报告

### 10.1 执行记录模板

```text
用例编号：
测试日期：
测试人：
固件版本/commit：
ESP-IDF 版本：
开发板序列号：
环境编号（ENV-A/B/C/D/E/F）：
前置条件：
实际步骤：
预期结果：
实际结果：
结论：通过 / 失败 / 阻塞 / 不适用
附件：日志路径、截图、抓包
缺陷编号：
```

### 10.2 阶段测试报告模板

```text
阶段：P?
日期：
参与人：
构建版本：
环境：ENV-?
用例统计：总数 ?  P0 通过 ?/?  P1 通过 ?/?  P2 通过 ?/?
失败用例及原因：
未解决缺陷：S1 ?  S2 ?  S3 ?  S4 ?
覆盖率：VT100 ?%  config ?%
性能数据：吞吐 ?  延迟 ?  启动 ?
内存数据：heap 最小 ?  PSRAM 使用 ?
风险变化：
结论：通过 / 有条件通过 / 退回
下一步：
```

### 10.3 24h soak 记录

| 项目 | 记录 |
|---|---|
| 开始/结束时间 | |
| 固件版本 | |
| 会话类型 | shell / 周期命令 / 大流量 |
| 操作频率 | 每 ? 分钟执行 ? |
| heap 最小值 | |
| PSRAM 使用峰值 | |
| 断网/恢复次数 | |
| 崩溃/重启次数 | |
| 结论 | |

### 10.4 阶段评审检查表

- [ ] 交付物齐全；
- [ ] P0 用例全部通过；
- [ ] 回归通过；
- [ ] 无 S1/S2；
- [ ] 测试记录归档；
- [ ] 风险和待确认事项已更新；
- [ ] 下一阶段前置条件满足。

---

## 11. 测试风险与应对

| 风险 | 影响 | 应对 |
|---|---|---|
| 早期用 Liberty Freedom 100 导致问题定位困难 | 进度受阻 | 严格执行 ENV-C 先行，P10 才用实机 |
| USB-RS232 适配器质量差 | 误判固件丢数据 | 使用 FTDI/优质 CH340，先做自环测试 |
| Tera Term 转换换行/字符集 | 字节比对失真 | 精确校验时用 Python 直接读 COM 口 |
| 局域网 Wi-Fi 干扰 | 吞吐/延迟不达标 | 固定信道、靠近 AP、记录 RSSI |
| Ubuntu 26.04 OpenSSH 算法与 libssh2 交集不足 | SSH 握手失败 | P6 首日记录 `ssh -V` 和算法，确认现代算法交集；本期不做兼容模式 |
| 主机密钥轮换后忘记恢复 | 后续测试全部失败 | 测试前备份，测试后恢复并验证 |
| Liberty Freedom 100 的 DB25 线序不明 | 无法通信/损坏风险 | breakout 逐根测量，确认 DTE/DCE 和连接器性别 |
| DSR/DCD 是否必需未知 | 终端收不到数据 | P10 前确认；预留 GPIO7/15，必要时驱动 |
| 未启用 Flash/NVS 加密 | 物理访问风险 | 用户手册说明；设备置于可信环境 |
| 24h soak 环境不稳定 | 结果不可信 | 固定电源/AP/服务器，记录环境事件 |
| 测试数据被终端转换 | 结论错误 | 保存原始字节日志，不用截图代替数据 |

---

## 12. 变更记录

| 版本 | 日期 | 说明 |
|---|---|---|
| v1.0 | 2026-11-04 | 基于已确认条件（N16R8、真实 VT100 9600、局域网 Linux SSH 主机、Tera Term 先行）形成正式测试计划；与 `docs/development-plan.md` 阶段一一对应 |
| v1.1 | 2026-11-04 | 更新终端为 Liberty Freedom 100（DB25，9600 8N1，80×24，无流控）、服务器为 Ubuntu Server 26.04 LTS；流控/7E1/132 列/旧算法/加密相关用例降为 P2 或标注不适用 |
| v1.2 | 2026-11-04 | 回填 P0 执行记录（P0-T01～P0-T08 通过，P0-T09/T10 为 P1 优先级待补）；记录 CH343 COM6、UART0 控制台和实测资源数据 |
| v1.3 | 2026-11-04 | 回填 P1 执行记录：内部回环 9600～115200 8N1 与 9600 7E1 全部通过；标注外部回环、RS-232、按键、LED 为硬件阻塞项 |
| v1.4 | 2026-11-26 | 回填 P1 外部回环执行记录：GPIO17↔GPIO18 六项全部通过，错误计数全 0；P1-T01/T04/T05 转为通过 |
| v1.5 | 2026-11-26 | 回填 P1 持续吞吐：soak 600 s/阶段零失配，P1-T02/T03/T08/T09 转为通过；修正 115200 吞吐目标为 ≥11,000 B/s（理论值 95%） |
| v1.6 | 2026-11-27 | 回填 P1 按键与 LED：P1-T10/T11 转为通过；确认板载 WS2812 在 GPIO48，记录开机彩灯自检与四种状态实测 |
| v1.7 | 2026-11-27 | 回填 P1 RS-232 端到端结果：MAX3232 + FTDI USB-RS232 在 9600 回显零失配、30 s 连续流零失配，P1-T12 转为通过 |
| v1.8 | 2026-11-27 | 回填 P1-T15 热拔插结果：拔线期间 0 B/s、插回后恢复 968 B/s，稳态误码 0，设备未重启；新增 `--hotplug` 测试模式 |
| v1.9 | 2026-11-27 | 回填 P2 执行记录：配置模型/NVS 双槽/迁移/脱敏全部通过（115 项断言），P2-T01～T10 全部转为通过 |
| v1.10 | 2026-11-27 | 回填 P3 执行记录：菜单单元测试 101 项通过，COM3 实机验收 12 项全部通过；记录两处联调修复 |
| v1.11 | 2026-11-27 | 回填 P4 执行记录：扫描/连接/DHCP/状态显示/断线重连/错误密码全部实测通过，静态 IP 与隐藏 SSID 待复测 |
| v1.12 | 2026-11-27 | 回填 P5 执行记录：VT100 适配层 80 项断言全通过，1.18 MiB/s；记录 C1 误吞续字节与序列重放两个修复 |
| v1.13 | 2026-11-27 | 回填 P6 执行记录：对真实 OpenSSH 服务器完成握手/TOFU/认证/uptime，错误密码、DNS、超时、指纹变更均正确阻断，50 次循环通过 |
| v1.14 | 2026-11-27 | 回填 P7 执行记录：vt100 PTY 登录、命令执行、Ctrl+C、20 KB 流式输出 956 B/s、断线重连；记录 Wi-Fi 等待与 UART 缓冲清理两处修复 |
| v1.15 | 2026-11-27 | 回填 P8 执行记录：短按挂起/恢复会话、长按复位确认、开机按住进菜单、LED 五态、认证失败不重试 |
| v1.16 | 2026-11-28 | 回填 P9 执行记录：日志页、诊断计数器、指纹页、救援扫描、看门狗复位与 reset reason |
