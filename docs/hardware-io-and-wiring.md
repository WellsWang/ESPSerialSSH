# ESP32-S3 I/O 分配与模块连线说明

| 项目 | 内容 |
|---|---|
| 文档版本 | v1.0 |
| 日期 | 2026-12-01 |
| 适用硬件 | ESP32-S3-DevKitC-1 N16R8 + MAX3232；自建载板参考 AMS1117-3.3 / CH340C / WS2812B |
| 适用范围 | 引脚分配、模块接线、器件选型、PCB 设计校核 |
| 相关文档 | `docs/requirements.md` §6、`docs/hardware-wiring.md`、`firmware/main/Kconfig.projbuild` |

> 本文把固件实际使用的 GPIO、各模块的连接逻辑和关键器件规格集中到一处。
> 引脚以 `firmware/main/Kconfig.projbuild` 和 `firmware/sdkconfig` 为准；当前样机为
> ESP32-S3-DevKitC-1 N16R8，板载 USB-UART 实测为 **CH343**（不是 CH340），板载
> WS2812 数据脚为 **GPIO48**。
>
> 文中 **AMS1117、CH340、独立 WS2812** 部分为自建载板 / 自定义 PCB 的参考方案，
> 用于后续硬件定型；当前样机使用开发板板载 LDO 和板载 USB-UART，不需要重复搭建。

---

## 1. 系统组成与数据流

### 1.1 系统框图

```text
                     +---------------------------+
   USB-C 5V ────────►| AMS1117-3.3  (5V -> 3V3)  |──────┬────► 3V3 rail
                     +---------------------------+      │
                                                        ├────► ESP32-S3 3V3
                                                        ├────► MAX3232 VCC
                                                        ├────► CH340 VCC
                                                        └────► 上拉 / 跳线

   USB-C D+/D- ─────► CH340C ──UART0(GPIO43/44)──► ESP32-S3
                        └──DTR/RTS──► 自动下载 ──► EN / GPIO0

   ESP32-S3 GPIO17 ──► MAX3232 T1IN ──► T1OUT ──► DB25.3 (RXD)
   ESP32-S3 GPIO18 ◄── MAX3232 R1OUT ◄── R1IN ◄── DB25.2 (TXD)
   ESP32-S3 GND   ◄──► MAX3232 GND  ◄────────────► DB25.7 (GND)

   ESP32-S3 GPIO48 ──► WS2812B DIN
   ESP32-S3 GPIO4  ◄── 按键 ──► GND
   ESP32-S3 GPIO5  ◄── 跳线 ──► 3V3 (高 = TeleVideo 910, 低 = VT100)
```

### 1.2 连接逻辑说明

设备同时有 **两路完全独立的串口**，这是整块硬件的核心：

| 通路 | ESP32-S3 侧 | 对端 | 用途 |
|---|---|---|---|
| 终端串口 | UART1：GPIO17 TX / GPIO18 RX | MAX3232 → DB25 → VT100 终端 | 业务数据：键盘输入、屏幕输出 |
| 调试串口 | UART0：GPIO43 TX / GPIO44 RX | CH340/CH343 → USB-C | 日志、烧录、`idf.py monitor` |
| 原生 USB | GPIO19/20 | USB-C（USB Serial/JTAG） | 备用控制台 / JTAG 调试 |

数据方向：

1. **终端 → SSH**：终端 TXD → DB25 引脚 2 → MAX3232 `R1IN` → `R1OUT` → GPIO18（UART1 RX）→ 固件 → Wi-Fi → SSH 服务器。
2. **SSH → 终端**：SSH 服务器 → 固件 → GPIO17（UART1 TX）→ MAX3232 `T1IN` → `T1OUT` → DB25 引脚 3 → 终端 RXD。
3. **调试 / 烧录**：USB-C → CH340 → GPIO43/44（UART0）+ DTR/RTS 自动下载电路 → EN / GPIO0。
4. **电源**：USB-C 5 V → AMS1117-3.3 → 3V3 给 ESP32-S3、MAX3232、CH340 和上拉电路。
5. **状态指示**：GPIO48 → WS2812B 的 DIN，固件用 RMT 产生 800 kHz 单线协议。
6. **人机输入**：GPIO4 按键（低有效）；GPIO5 跳线选择终端类型。

> UART0 和 UART1 分开，保证调试日志不会混入终端数据流。这是需求
> `HR-02` / `FR-03-01` 的硬性要求。

### 1.3 网络连接表（Netlist）

| 网络 | 起点 | 终点 | 说明 |
|---|---|---|---|
| `5V` | USB-C VBUS | AMS1117 `IN`、WS2812 VDD（可选） | 经保险丝 / 防反接 |
| `3V3` | AMS1117 `OUT` | ESP32-S3 `3V3`、MAX3232 `VCC`、CH340 `VCC`、上拉 | 22 µF + 0.1 µF |
| `GND` | USB-C GND | 所有模块 GND、DB25 引脚 7 | 单点 / 星形接地 |
| `UART1_TX` | GPIO17 | MAX3232 `T1IN`（11） | ESP32 输出 |
| `UART1_RX` | GPIO18 | MAX3232 `R1OUT`（12） | ESP32 输入 |
| `RS232_TXD` | MAX3232 `T1OUT`（14） | DB25 引脚 3（RXD） | 设备 → 终端 |
| `RS232_RXD` | DB25 引脚 2（TXD） | MAX3232 `R1IN`（13） | 终端 → 设备 |
| `UART0_TX` | GPIO43 | CH340 `RXD`（3） | 控制台输出 |
| `UART0_RX` | GPIO44 | CH340 `TXD`（2） | 控制台输入 |
| `USB_DP` | USB-C D+ | CH340 `UD+`（5） | 串 22 Ω |
| `USB_DM` | USB-C D- | CH340 `UD-`（6） | 串 22 Ω |
| `LED_DIN` | GPIO48 | WS2812B `DIN` | 串 330 Ω |
| `BTN` | GPIO4 | 按键 → GND | 内部上拉，低有效 |
| `STRAP` | GPIO5 | 跳线 → 3V3 / 10 kΩ → GND | 高 = TV910，低 = VT100 |
| `EN` | 自动下载 Q1 集电极 | ESP32 `EN` | 10 kΩ 上拉 |
| `IO0` | 自动下载 Q2 集电极 | ESP32 `GPIO0` | 10 kΩ 上拉 |

### 1.4 当前样机最小接线清单

使用 ESP32-S3-DevKitC-1 + 现成 MAX3232 模块时，只需要下面这些线：

| 序号 | 从 | 到 | 说明 |
|---|---|---|---|
| 1 | DevKitC-1 `3V3` | MAX3232 `VCC`（16） | 3.3 V 供电 |
| 2 | DevKitC-1 `GND` | MAX3232 `GND`（15） | 公共地 |
| 3 | DevKitC-1 `IO17` | MAX3232 `T1IN`（11） | UART1 TX |
| 4 | DevKitC-1 `IO18` | MAX3232 `R1OUT`（12） | UART1 RX |
| 5 | MAX3232 `T1OUT`（14） | DB25 引脚 3（RXD） | 设备 → 终端 |
| 6 | DB25 引脚 2（TXD） | MAX3232 `R1IN`（13） | 终端 → 设备 |
| 7 | DB25 引脚 7（GND） | MAX3232 `GND`（15） | 信号地 |
| 8 | DevKitC-1 `IO4` | 按键一端 | 按键另一端接 GND |
| 9 | DevKitC-1 `IO5` | 跳线 → `3V3`（可选） | 短接 = TeleVideo 910，开路 = VT100 |

- 板载 WS2812 已经连到 GPIO48，**不需要外部接线**。
- 调试 / 烧录走板载 USB-C（CH343），**不需要外部 CH340**。
- 如果使用 MAX3232 裸芯片而不是模块，按 §3.3 补齐 C1–C5 电荷泵电容。
- 具体引脚级接线图见 §3.3；完整网络表见 §1.3。

---

## 2. ESP32-S3 I/O 分配

### 2.1 模组关键规格

| 项目 | 要求 |
|---|---|
| 模组 | **ESP32-S3-WROOM-1-N16R8**（16 MB Flash + 8 MB Octal PSRAM） |
| 内核 | 双核 Xtensa LX7，最高 240 MHz |
| 无线 | 2.4 GHz Wi-Fi 802.11 b/g/n，Bluetooth LE 5.0 |
| 供电 | 3.0–3.6 V，典型 3.3 V |
| 电流 | Wi-Fi 发射峰值约 355 mA，设计按 **500 mA** 预留 |
| GPIO | 3.3 V 电平，单脚最大 40 mA，**不耐 5 V** |
| 温度 | -40–85 °C（模组） |
| 天线 | PCB 天线，天线下方和前方需净空 ≥ 15 mm |

### 2.2 已使用引脚

| GPIO | 功能 | 方向 | 固件配置 | 连接 / 备注 |
|---|---|---|---|---|
| **GPIO4** | 配置按键 | 输入 | `CONFIG_ESPSERIALSSH_BUTTON_GPIO=4` | 按键另一端接 GND，内部上拉，低有效 |
| **GPIO5** | 终端型号选择 | 输入 | `CONFIG_ESPSERIALSSH_TERM_PROFILE_GPIO=5` | 内部下拉；低/悬空 = VT100，接 3V3 = TeleVideo 910 |
| **GPIO17** | UART1 TX | 输出 | `CONFIG_ESPSERIALSSH_UART_TX_GPIO=17` | → MAX3232 `T1IN`（11） |
| **GPIO18** | UART1 RX | 输入 | `CONFIG_ESPSERIALSSH_UART_RX_GPIO=18` | ← MAX3232 `R1OUT`（12） |
| **GPIO43** | UART0 TX | 输出 | ESP-IDF 默认控制台 | → CH340/CH343 `RXD` |
| **GPIO44** | UART0 RX | 输入 | ESP-IDF 默认控制台 | ← CH340/CH343 `TXD` |
| **GPIO48** | WS2812 数据 | 输出 | `CONFIG_ESPSERIALSSH_LED_GPIO=48` | 板载 RGB LED；v1.1 开发板为 GPIO38，可改配置 |
| **GPIO19** | USB D- | 双向 | 原生 USB | 只作 USB，不接其他外设 |
| **GPIO20** | USB D+ | 双向 | 原生 USB | 只作 USB，不接其他外设 |

### 2.3 预留与禁用引脚

| GPIO | 分类 | 说明 |
|---|---|---|
| GPIO0 | 启动 strapping | BOOT 按键 / 下载模式，外部不要强拉 |
| GPIO3 | 启动 strapping | JTAG 信号源选择，启动时保持默认 |
| GPIO45 | 启动 strapping | VDD_SPI 电压选择，不要外接 |
| GPIO46 | 启动 strapping | 启动模式 / ROM 日志，不要外接 |
| GPIO6 | 预留 | 原需求中的 UART1 CTS 候选 |
| GPIO7 | 预留 | 可选 MAX3232 `T2IN`，用于驱动 DSR/DCD；固件暂未使用 |
| GPIO15 | 预留 | 可选 MAX3232 `R2OUT`，用于检测 DTR；固件暂未使用 |
| GPIO26–32 | Flash 专用 | 模组内部 SPI Flash，禁止使用 |
| GPIO33–37 | Octal PSRAM 专用 | N16R8 的 8 MB Octal PSRAM 占用，禁止使用 |
| GPIO39–42 | JTAG | MTCK/MTDO/MTDI/MTMS，可作 GPIO 但会失去 JTAG |
| GPIO22–25 | 不存在 | ESP32-S3 没有这些编号 |

> **注意：** 需求文档 §6.2 曾把 GPIO5 规划为 UART1 RTS。当前固件已将 GPIO5
> 改为终端型号选择跳线。若后续启用 RTS/CTS 硬件流控，必须重新分配 GPIO5，
> 不能与跳线共用。

### 2.4 电气约束

- **所有 GPIO 都是 3.3 V 电平，不能直接接 5 V**。CH340 若用 5 V 供电，其 TXD
  会输出 5 V，必须给 CH340 供 3.3 V 或加电平转换。
- 单个 GPIO 持续电流建议 ≤ 20 mA，绝对最大 40 mA；WS2812 数据脚只取输入电流，
  不需要驱动能力。
- GPIO 在上电复位期间可能短暂浮动，按键、跳线、MAX3232 输入都不要给强驱动。
- 使用 Octal PSRAM 的 N16R8 模组时，GPIO33–37 不可引出；若换成 Quad PSRAM
  模组，需重新核对模组数据手册。

### 2.5 DevKitC-1 排针引出对照

| DevKitC-1 丝印 | GPIO | 本项目用途 | 接线 |
|---|---|---|---|
| `3V3` | — | 3.3 V 电源 | → MAX3232 `VCC`、跳线高电平、可选上拉 |
| `5V` | — | 5 V 电源 | 一般只作输入；不要从排针取大电流 |
| `GND` | — | 公共地 | → MAX3232 `GND`、DB25 引脚 7 |
| `IO4` | GPIO4 | 配置按键 | → 按键 → GND |
| `IO5` | GPIO5 | 终端型号跳线 | → 跳线 → 3V3（开路 = VT100） |
| `IO17` | GPIO17 | UART1 TX | → MAX3232 `T1IN`（11） |
| `IO18` | GPIO18 | UART1 RX | ← MAX3232 `R1OUT`（12） |
| `IO48` | GPIO48 | 板载 WS2812 | 板上已连，无需外部接线 |
| `IO43` / `IO44` | UART0 | 板载 CH343 控制台 | 板上已连，不要再并接外部 USB-UART |
| `IO19` / `IO20` | USB | 板载原生 USB | 板上已连，不要复用 |

> DevKitC-1 的 `3V3` 排针由板载 LDO 提供，外接 MAX3232（约 1 mA）没有问题；
> 不要从这里给 WS2812 灯带、电机等大电流负载供电。

---

## 3. 分模块连线

### 3.1 电源输入与 AMS1117-3.3

```text
 USB-C VBUS 5V
      │
     [F1] 自恢复保险丝 0.75 A（可选）
      │
     [D1] P-MOSFET 理想二极管防反接（可选；肖特基压降会吃掉 LDO 余量）
      │
      ├── C_in 10 µF + 0.1 µF ── GND
      │
      ├──► AMS1117-3.3  IN
      │         │
      │        GND
      │         │
      │        OUT ──┬── C_out 22 µF（钽电容或低 ESR 陶瓷）+ 0.1 µF ── GND
      │              │
      │              └──► 3V3：ESP32-S3 / MAX3232 / CH340 / 上拉 / 跳线
      │
      ├──► WS2812 VDD（若用 5 V 供电，见 §3.4）
      └──► 其他 5 V 外设
```

| AMS1117-3.3 引脚（SOT-223） | 连接 |
|---|---|
| 1（GND / ADJ） | GND |
| 2（VOUT） | 3V3 输出 |
| 3（VIN） | USB 5 V |
| 散热片（Tab） | 与 VOUT 相连，铺铜散热 |

设计要点：

- 输入电容 **10 µF + 0.1 µF**，输出电容 **22 µF 钽电容**（数据手册要求，陶瓷电容
  需确认 ESR 稳定性）+ 0.1 µF。
- AMS1117 最大 1 A，但 SOT-223 散热有限；本机 3.3 V 峰值约 0.6 A，
  压差 1.7 V 时耗散约 **1 W**，必须铺铜或改用 Buck。
- USB 5 V 最低 4.75 V 时仍有 1.45 V 压差，满足 AMS1117 的 1.3 V 最大压差要求。
  若串入肖特基防反接二极管（压降约 0.5 V），余量只剩 0.95 V，重载时可能
  掉出稳压区；建议改用 P-MOSFET 理想二极管，或省略防反接器件。
- 若使用 USB-C 受电，CC1/CC2 各接 **5.1 kΩ 下拉到 GND**，否则部分充电器不输出 5 V。

### 3.2 CH340 USB-UART 与自动下载

当前开发板使用 **CH343**，自建板推荐 **CH340C**（SOP-16，内置时钟，无需晶振）。
两者与 ESP32 的连接方式相同。

```text
 USB-C D+ ──[22Ω]── CH340 UD+ (5)
 USB-C D- ──[22Ω]── CH340 UD- (6)

 CH340 VCC (16) ◄── 3V3
 CH340 V3  (4)  ──► 3V3            （3.3 V 工作；5 V 工作时改为 0.1 µF 到 GND）
 CH340 GND (1)  ──► GND
 CH340 TXD (2)  ──► ESP32 GPIO44（UART0 RX）
 CH340 RXD (3)  ◄── ESP32 GPIO43（UART0 TX）
 CH340 DTR#(13) ──► 自动下载 Q1
 CH340 RTS#(14) ──► 自动下载 Q2
```

**自动下载电路（双 NPN 交叉耦合）：**

```text
 CH340 DTR# ──[10k]── Q1.B        Q1.C ──► ESP32 EN
 CH340 RTS# ───────── Q1.E

 CH340 RTS# ──[10k]── Q2.B        Q2.C ──► ESP32 GPIO0
 CH340 DTR# ───────── Q2.E

 Q1/Q2：NPN，例如 S8050 / MMBT3904
 EN、GPIO0 各保留 10 kΩ 上拉到 3V3（开发板已有）
```

| DTR# | RTS# | Q1 | Q2 | EN | GPIO0 | 动作 |
|---|---|---|---|---|---|---|
| 1 | 1 | 关 | 关 | 1 | 1 | 正常运行 |
| 0 | 1 | 关 | 开 | 1 | 0 | 进入下载模式 |
| 1 | 0 | 开 | 关 | 0 | 1 | 复位 |
| 0 | 0 | 关 | 关 | 1 | 1 | 正常运行 |

注意事项：

- **CH340 的 V3 脚不能悬空**：3.3 V 供电时接 VCC；5 V 供电时接 0.1 µF 到 GND。
- CH340 供 3.3 V 时，TXD/RXD 也是 3.3 V，可直接接 ESP32。
- CH340G 需要 12 MHz 晶振（XI/XO，22 pF 负载电容）；CH340C 内置时钟，7/8 脚
  可悬空。自建板优先选 **CH340C**。
- DevKitC-1 的 GPIO43/44 已经接到板载 CH343，**不要再并接外部 CH340**；
  只有用 ESP32-S3 模组自建板时才这样接。
- 原生 USB（GPIO19/20）也可以烧录和看日志，不需要自动下载电路；CH340 只是
  兼容传统串口工具和 `idf.py -p COMx` 的方式。

### 3.3 MAX3232 与 DB25 / DB9

```text
 ESP32-S3                     MAX3232 (16 pin)              DB25（终端 DTE）
 ─────────────────────────────────────────────────────────────────────────────
 GPIO17 (UART1 TX) ─────────► T1IN  (11)
                                T1OUT (14) ───────────────► 引脚 3  RXD
 GPIO18 (UART1 RX) ◄───────── R1OUT (12)
                                R1IN  (13) ◄─────────────── 引脚 2  TXD

 3V3 ────────────────────────► VCC   (16)   ┌── C5 0.1 µF ──┐
                                             └────── GND ────┘
 GND ────────────────────────► GND   (15) ─────────────────► 引脚 7  GND
```

电荷泵电容（必须接，否则 RS-232 输出幅度不足）：

| 电容 | 连接 | 规格 |
|---|---|---|
| C1 | 引脚 1（C1+）↔ 引脚 3（C1−） | 0.1 µF 陶瓷 |
| C2 | 引脚 4（C2+）↔ 引脚 5（C2−） | 0.1 µF 陶瓷 |
| C3 | 引脚 2（V+）↔ GND | 0.1 µF 陶瓷 |
| C4 | 引脚 6（V−）↔ GND | 0.1 µF 陶瓷；电解电容时正极接 GND |
| C5 | 引脚 16（VCC）↔ GND | 0.1 µF 陶瓷，靠近芯片 |

MAX3232 引脚定义：

| 引脚 | 名称 | 方向 | 本项目连接 |
|---|---|---|---|
| 1 | C1+ | — | C1 → 引脚 3 |
| 2 | V+ | 电源 | C3 → GND（约 +5.5 V） |
| 3 | C1− | — | C1 → 引脚 1 |
| 4 | C2+ | — | C2 → 引脚 5 |
| 5 | C2− | — | C2 → 引脚 4 |
| 6 | V− | 电源 | C4 → GND（约 −5.5 V） |
| 7 | T2OUT | RS-232 输出 | 可选：DSR / DCD |
| 8 | R2IN | RS-232 输入 | 可选：DTR |
| 9 | R2OUT | TTL 输出 | 可选：GPIO15 |
| 10 | T2IN | TTL 输入 | 可选：GPIO7 |
| 11 | T1IN | TTL 输入 | **GPIO17（UART1 TX）** |
| 12 | R1OUT | TTL 输出 | **GPIO18（UART1 RX）** |
| 13 | R1IN | RS-232 输入 | **DB25 引脚 2（TXD）** |
| 14 | T1OUT | RS-232 输出 | **DB25 引脚 3（RXD）** |
| 15 | GND | 地 | ESP32 GND + DB25 引脚 7 |
| 16 | VCC | 电源 | 3V3 + 0.1 µF 去耦 |

DB25 线序（终端为 DTE）：

| DB25 | 信号 | 方向（相对终端） | 设备侧连接 |
|---|---|---|---|
| 1 | 保护地 | — | 机壳 / 屏蔽（可选） |
| 2 | TXD | 终端 → 设备 | MAX3232 `R1IN`（13） |
| 3 | RXD | 设备 → 终端 | MAX3232 `T1OUT`（14） |
| 4 | RTS | 终端 → 设备 | 可选，需第 2 路接收器 |
| 5 | CTS | 设备 → 终端 | 可选，需第 2 路驱动器 |
| 6 | DSR | 设备 → 终端 | 可选，`T2OUT` |
| 7 | GND | — | GND |
| 8 | DCD | 设备 → 终端 | 可选，与 DSR 并联到 `T2OUT` |
| 20 | DTR | 终端 → 设备 | 可选，`R2IN` |

DB9 DCE 侧对应关系（使用 DB25→DB9 转接时）：

| DB9 | 信号 | 方向（DCE） | 说明 |
|---|---|---|---|
| 1 | DCD | 输出 | 可选 |
| 2 | TXD | 输出 | → 终端 RXD |
| 3 | RXD | 输入 | ← 终端 TXD |
| 4 | DTR | 输入 | 可选 |
| 5 | GND | — | 地 |
| 6 | DSR | 输出 | 可选 |
| 7 | RTS | 输入 | 可选 |
| 8 | CTS | 输出 | 可选 |
| 9 | RI | — | 不用 |

> **TX/RX 不要接反：** ESP32 的 TX（GPIO17）必须进 MAX3232 的 TTL 输入
> `T1IN`，MAX3232 的 RS-232 输出 `T1OUT` 必须进终端的 RXD。
>
> **严禁把 RS-232 的 ±5–±12 V 直接接到 ESP32 任何 GPIO。**
>
> 使用现成 MAX3232 模块时，确认模块供电为 **3.3 V**（有些模块带 5 V/3.3 V
> 跳线）。若模块被供 5 V，其 `R1OUT`/`R2OUT` 会输出 5 V，可能损坏 ESP32 GPIO。
>
> Liberty Freedom 100 的 DB25 连接器性别和实际线序仍需实测确认（需求 R-01 /
> P10）；首次联调建议用万用表确认引脚 2/3/7。

### 3.4 WS2812B RGB LED

```text
 3V3 ──┬── VDD
       └── C 100 nF ── GND

 GPIO48 ──[330Ω]── DIN

 GND ────────────── GND
 DOUT ───────────── 不用（或接下一颗 LED 的 DIN）
```

5 V 供电时（推荐用于多颗 LED 或要求亮度一致）：

```text
 5V ──┬── VDD
      └── C 100 nF + 100 µF ── GND

 GPIO48 ──► 74AHCT125（3.3 V → 5 V 电平转换）──[330Ω]── DIN
```

说明：

- WS2812B 在 5 V 供电时 `VIH ≈ 0.7 × VDD = 3.5 V`，ESP32 的 3.3 V 输出处于
  临界状态。**推荐 5 V 供电 + 74AHCT125 电平转换**；单颗板载 LED 直接 3.3 V
  供电在 DevKitC-1 上实测可用，但低于数据手册 3.5 V 下限，属于工程折中。
- 数据线串 **330 Ω**，每颗 LED 的 VDD-GND 之间放 **100 nF**，整条灯带入口放
  **100–1000 µF** 电解电容。
- WS2812B 全白单颗约 60 mA；本项目只用 1 颗状态灯，按 60 mA 预留即可。
- ESP-IDF 的 `led_strip` 组件用 RMT 生成时序，固件已配置 GPIO48。

### 3.5 按键与终端型号跳线

```text
 3V3
  │
 [10k]  （可选，内部上拉已开启）
  │
 GPIO4 ──┬── 按键 ── GND
         │
        [100nF]  （可选消抖，到 GND）
```

```text
 GPIO5 ──┬── [10k] ── GND      （内部下拉已开启，外部可选）
         │
         └── 跳线 ── 3V3       （短接 = TeleVideo 910，开路 = VT100）
```

- 按键为 **低有效**：松开时 GPIO4 = 高，按下时 = 低。固件 10 ms 轮询、30 ms
  消抖，短按 50 ms–1 s，长按 10 s。
- GPIO5 在启动时采样一次：低 = VT100 配置，高 = TeleVideo 910 配置。该脚
  **不是** strapping 脚，可以安全用作普通输入。
- 若不需要双终端支持，可将 GPIO5 固定接 GND，固件按 VT100 运行。

### 3.6 可选 DSR / DCD / DTR（预留）

部分 VT100 终端只有在 DSR/DCD 有效时才允许输入。MAX3232 的第 2 通道可做这件事：

```text
 GPIO7  ──► T2IN  (10)
             T2OUT (7) ──► DB25 引脚 6 (DSR) + 引脚 8 (DCD)

 DB25 引脚 20 (DTR) ──► R2IN (8)
                         R2OUT (9) ──► GPIO15
```

- **当前固件尚未驱动 GPIO7/GPIO15**，这部分只是硬件预留。
- 未使用的 TTL 输入（T2IN）接 VCC，未使用的 RS-232 输入（R2IN）接 GND，
  避免悬空振荡。
- MAX3232 只有 2 路驱动器 / 2 路接收器；若同时需要 DSR、DCD、CTS，应改用
  MAX3243（3T/5R）或使用完整信号的 RS-232 模块。
- 也可以在 DB25 插头内部把 DTR 短接到 DSR/DCD（三线 null-modem 做法），
  不占用 GPIO。

---

## 4. 芯片规格要求

### 4.1 关键器件选型表

| 器件 | 推荐型号 | 封装 | 关键规格 | 本项目要求 |
|---|---|---|---|---|
| 主控模组 | ESP32-S3-WROOM-1-N16R8 | 模组 | 3.0–3.6 V，16 MB Flash，8 MB Octal PSRAM，2.4 GHz Wi-Fi + BLE 5.0 | 必须 |
| 3.3 V LDO | AMS1117-3.3 | SOT-223 | 4.75–15 V 输入，3.3 V ±1%，1 A，压差 1.3 V @ 800 mA | 推荐；大电流时改 Buck |
| USB-UART | CH340C | SOP-16 | USB 2.0 全速，50 bps–2 Mbps，3.3/5 V，内置时钟，12 mA | 自建板推荐 |
| USB-UART（备选） | CH340G | SOP-16 | 同上，需 12 MHz 晶振 | 备选 |
| USB-UART（当前板） | CH343 | — | 开发板板载，功能等价；WCH 驱动与 CH340 不同 | 当前样机 |
| RS-232 收发器 | MAX3232（MAX3232E 优先） | SOP-16 / DIP-16 | 3.0–5.5 V，2T/2R，250 kbps，0.1 µF 电荷泵 | 必须 |
| RGB LED | WS2812B | 5050 | 3.5–5.3 V，24-bit GRB，800 kbps，20 mA/通道 | 推荐 |
| USB 连接器 | USB-C 16 pin | — | 5 V 受电 / USB 2.0 | 推荐 |
| USB ESD | USBLC6-2SC6 | SOT-23-6 | D+/D- ESD 保护 | 推荐 |
| RS-232 TVS | SMBJ15CA（双向） | SMB / DO-214 | 15 V 关断，钳位 < 25 V，适配 ±12 V RS-232 | 长线推荐 |
| 按键 | 6×6 mm 轻触开关 | — | 低有效，内部上拉 | 必须 |
| 跳线 | 2.54 mm 2-pin | — | 终端型号选择 | 推荐 |

### 4.2 ESP32-S3-WROOM-1-N16R8

| 参数 | 值 |
|---|---|
| 供电电压 | 3.0–3.6 V |
| 峰值电流 | Wi-Fi 发射约 355 mA，设计预留 500 mA |
| Flash | 16 MB SPI |
| PSRAM | 8 MB Octal（GPIO33–37 被占用） |
| Wi-Fi | 802.11 b/g/n，2.4 GHz，不支持 5 GHz |
| 蓝牙 | BLE 5.0 |
| GPIO 电平 | 3.3 V，不耐 5 V |
| 单脚电流 | 最大 40 mA |
| 天线净空 | ≥ 15 mm |

### 4.3 AMS1117-3.3

| 参数 | 值 |
|---|---|
| 输入电压 | 4.75–15 V（固定 3.3 V 版本） |
| 输出电压 | 3.3 V ±1% |
| 最大电流 | 1 A |
| 压差 | 1.3 V max @ 800 mA |
| 静态电流 | 约 5 mA |
| 输出电容 | **22 µF 钽电容**（数据手册要求） |
| 输入电容 | 0.1 µF + 10 µF |
| 保护 | 过流、过热关断 |
| 封装 | SOT-223（Tab 与 VOUT 相连） |

### 4.4 MAX3232

| 参数 | 值 |
|---|---|
| 供电电压 | 3.0–5.5 V |
| 驱动器 / 接收器 | 2 / 2 |
| 最高速率 | 250 kbps（115200 足够） |
| 电荷泵电容 | 0.1 µF × 4 + 0.1 µF 去耦 |
| RS-232 输出 | 3.3 V 供电时约 ±5.5 V |
| ESD | MAX3232E 为 ±15 kV HBM；普通型号 ±2 kV，长线建议外加 SMBJ15CA |
| 静态电流 | 约 1 mA |
| 封装 | SOP-16 / DIP-16 |

> **不要用 MAX232 代替。** MAX232 需要 5 V 供电和 1 µF 电容，直接接 3.3 V
> 无法正常工作；把 5 V 电平送进 ESP32-S3 还会损坏芯片。

### 4.5 CH340C / CH340G

| 参数 | 值 |
|---|---|
| USB | USB 2.0 全速（12 Mbps） |
| 串口速率 | 50 bps–2 Mbps |
| 供电 | 3.3 V 或 5 V |
| 3.3 V 工作 | V3 脚接 VCC |
| 5 V 工作 | V3 脚接 0.1 µF 到 GND |
| 时钟 | CH340C 内置；CH340G 需 12 MHz 晶振 + 22 pF |
| 电流 | 约 12 mA |
| 调制解调信号 | DTR#、RTS#、CTS#、DSR#、RI#、DCD# |
| 封装 | SOP-16 |

> 用 3.3 V 给 CH340 供电，TXD 才是 3.3 V，能直接接 ESP32 的 UART0 RX。
> 用 5 V 供电时必须加电平转换，否则 5 V 会灌进 GPIO44。

### 4.6 WS2812B

| 参数 | 值 |
|---|---|
| 供电 | 3.5–5.3 V（推荐 5 V） |
| 数据协议 | 单线，800 kbps，24-bit GRB |
| 数据高电平门限 | `VIH ≥ 0.7 × VDD`（5 V 时约 3.5 V） |
| 单通道电流 | 约 20 mA；全白约 60 mA |
| 数据时序 | T0H 0.4 µs，T1H 0.8 µs，周期 1.25 µs，复位 > 50 µs |
| 封装 | 5050（也有 2020 等小封装） |

> 5 V 供电 + 74AHCT125 是最稳妥的方案；直接 3.3 V 供电虽然常见，但低于
> 数据手册下限，只建议用于单颗板载指示灯。

### 4.7 关键无源器件

| 器件 | 规格 | 用途 |
|---|---|---|
| 去耦电容 | 0.1 µF X7R 50 V | 每个芯片 VCC-GND |
| LDO 输出电容 | 22 µF 钽 / 低 ESR | AMS1117 稳定性 |
| LED 储能电容 | 100 µF 电解 | WS2812 入口 |
| LED 数据电阻 | 330 Ω | 抑制振铃 |
| USB 串阻 | 22 Ω | D+/D- 匹配 |
| USB-C CC 下拉 | 5.1 kΩ × 2 | 受电识别 |
| 上拉 / 下拉 | 10 kΩ | 按键、EN、GPIO0、跳线 |
| RS-232 保护 | SMBJ15CA / PESD15VL1BA | 长线 ESD / 浪涌 |

---

## 5. 电源预算与热设计

### 5.1 3.3 V 负载预算

| 负载 | 典型 | 峰值 | 说明 |
|---|---|---|---|
| ESP32-S3（Wi-Fi） | 120 mA | 500 mA | 发射瞬间 |
| CH340C | 12 mA | 20 mA | USB 枚举 / 收发 |
| MAX3232 | 1 mA | 3 mA | 电荷泵 |
| WS2812B（1 颗） | 5 mA | 60 mA | 全白 |
| 上拉 / 跳线 / 其他 | < 1 mA | 1 mA | — |
| **合计** | **约 140 mA** | **约 580 mA** | 峰值按 600 mA 设计 |

### 5.2 5 V 输入预算

- LDO 的输入电流约等于输出电流：3.3 V 峰值 580 mA 时，5 V 输入约 585 mA；
  多出的 1.7 V 压差以热耗散形式消耗（效率约 66%）。
- 若 WS2812 由 5 V 直接供电，5 V 峰值再增加 60 mA。
- **建议 USB 5 V 电源 ≥ 1 A**，留出 Wi-Fi 瞬态和 USB 线损余量。

### 5.3 AMS1117 热耗散

| 工况 | 3.3 V 电流 | 压差 | 耗散 | 备注 |
|---|---|---|---|---|
| 典型 | 140 mA | 1.7 V | 0.24 W | 安全 |
| 峰值（短时） | 580 mA | 1.7 V | 0.99 W | 需铺铜，短时允许 |
| 持续满载 | 580 mA | 1.7 V | 0.99 W | SOT-223 较热，建议 Buck |

SOT-223 的 θJA 约为 60–100 °C/W（取决于铜箔面积）。1 W 耗散在 25 °C 环境下
可能让结温升到 85–125 °C。**若设备需要长时间满负载 Wi-Fi + LED，建议改用
5 V→3.3 V Buck（如 MP1584、TPS5430）**，或者保证 ≥ 2 cm² 的散热铺铜。

---

## 6. PCB 布局与保护建议

1. **天线净空**：ESP32-S3 模组天线区域下方和前方 15 mm 内不要走线、铺铜或放金属件。
2. **USB 差分对**：D+/D- 尽量等长、并行、短，90 Ω 差分阻抗；ESD 器件靠近连接器。
3. **晶振**（CH340G）：12 MHz 晶振尽量靠近 XI/XO，负载电容地回流短。
4. **电荷泵电容**：MAX3232 的 C1–C4 紧贴芯片，引线越短越好；否则串口误码。
5. **LDO**：输入/输出电容紧贴 AMS1117；散热 Tab 大面积铺铜并打过孔。
6. **地平面**：数字地、RS-232 地、USB 地在连接器附近单点汇合；避免地环路。
7. **RS-232 保护**：DB25/DB9 的 TXD/RXD 加 SMBJ15CA 双向 TVS；长线或工业环境建议
   使用隔离型收发器（如 ADM3251E、MAX3250）。
8. **WS2812**：数据线串 330 Ω，LED 电源入口放 100 µF，避免 LED 刷新时拉低 3V3。
9. **测试点**：至少预留 `3V3`、`GND`、`GPIO17`、`GPIO18`、`GPIO43`、`GPIO44`、
   `EN`、`GPIO0` 的测试点或排针。
10. **丝印**：在 DB25/DB9 旁标注 TXD/RXD/GND，在跳线旁标注 `VT100 / TV910`。

---

## 7. 上电与联调检查表

### 7.1 断电检查

- [ ] 3V3 与 GND 之间不短路。
- [ ] 5 V 与 GND 之间不短路。
- [ ] MAX3232 的 C1–C4 没有跨接到 3V3 或 GND。
- [ ] DB25 引脚 2/3 没有直接接到 3V3 或 GND。
- [ ] CH340 的 V3 脚连接正确（3.3 V 接 VCC，5 V 接 0.1 µF 到 GND）。
- [ ] WS2812 的 VDD/GND 没有反接。
- [ ] 跳线 GPIO5 默认开路或接 GND（VT100）。

### 7.2 上电检查

| 测点 | 预期 | 说明 |
|---|---|---|
| USB 5 V | 5.0 V ±5% | 空载 / 满载 |
| 3V3 | 3.3 V ±2% | LDO 输出 |
| MAX3232 引脚 2（V+） | +5.0–+6.0 V | 电荷泵正常 |
| MAX3232 引脚 6（V−） | −5.0–−6.0 V | 电荷泵正常 |
| MAX3232 引脚 14（T1OUT，空闲） | −5–−6 V | UART 空闲为 mark |
| GPIO17（UART1 TX，空闲） | 3.3 V | 无数据时为高 |
| GPIO4（按键松开） | 3.3 V | 内部上拉 |
| GPIO5（跳线开路） | 0 V | 内部下拉 |

### 7.3 固件启动日志核对

```text
I (xxx) term_strap: strap GPIO5 = low -> VT100
I (xxx) terminal_uart: UART1 ready: 9600 8N1, TX=GPIO17 RX=GPIO18
I (xxx) board_led: WS2812 status LED ready on GPIO48
I (xxx) board_button: button ready on GPIO4 (active low)
```

- 若 `GPIO5` 读到 high，说明跳线短接到 3V3，终端按 TeleVideo 910 处理。
- 若 LED 不亮，确认开发板版本：v1.0 为 GPIO48，v1.1 为 GPIO38；改
  `CONFIG_ESPSERIALSSH_LED_GPIO` 后重新编译。
- 若串口无输出，先测 T1OUT 空闲电平是否为负，再检查 DB25 引脚 2/3 是否接反。

### 7.4 终端联调

1. 终端设为 **9600 8N1、无流控**。
2. 用 USB-RS232 适配器代替终端，运行 `tools/rs232_echo_test.py` 做回环验证。
3. 确认能收能发后，再接入 Liberty Freedom 100。
4. 若终端要求 DSR/DCD，按 §3.6 增加第 2 通道驱动或做连接器侧回环。

---

## 8. 固件配置对应表

| 功能 | Kconfig 选项 | 默认值 | 对应硬件 |
|---|---|---|---|
| UART1 TX | `CONFIG_ESPSERIALSSH_UART_TX_GPIO` | 17 | MAX3232 `T1IN`（11） |
| UART1 RX | `CONFIG_ESPSERIALSSH_UART_RX_GPIO` | 18 | MAX3232 `R1OUT`（12） |
| 终端波特率 | `CONFIG_ESPSERIALSSH_UART_BAUD` | 9600 | 终端串口参数 |
| 配置按键 | `CONFIG_ESPSERIALSSH_BUTTON_GPIO` | 4 | 按键 → GND |
| 状态 LED | `CONFIG_ESPSERIALSSH_LED_GPIO` | 48 | WS2812 `DIN`；-1 关闭 |
| 终端型号跳线 | `CONFIG_ESPSERIALSSH_TERM_PROFILE_GPIO` | 5 | 低 = VT100，高 = TV910 |
| 终端型号来源 | `CONFIG_ESPSERIALSSH_TERM_PROFILE_STRAP` | 开 | 使用 GPIO5 采样 |
| 调试控制台 | `CONFIG_ESP_CONSOLE_UART_DEFAULT` | 开 | UART0 GPIO43/44 → CH340/CH343 |
| 原生 USB | `CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG` | 开 | GPIO19/20 |

> Kconfig 的 GPIO 范围虽然写到 0–48，但不是所有编号都可用。修改前先核对
> §2.2/§2.3 的禁用引脚表，避免占用 Flash、PSRAM、USB 或 strapping 脚。

---

## 9. 已知差异与待确认事项

| 编号 | 事项 | 说明 |
|---|---|---|
| D-01 | 当前样机与自建板差异 | 当前为 DevKitC-1 + 外接 MAX3232 模块；AMS1117/CH340/独立 WS2812 为自建载板参考方案，尚未打样 |
| D-02 | USB-UART 型号 | 当前开发板实测为 **CH343**，不是 CH340；两者连线/功能等价，WCH 驱动不同，文中 CH340 为自建板推荐 |
| D-03 | GPIO5 用途变更 | 需求 §6.2 原规划 GPIO5 为 UART1 RTS；现固件用于终端型号选择。启用 RTS 前必须重新分配 |
| D-04 | DSR/DCD | GPIO7/GPIO15 已预留，固件尚未驱动；Freedom 100 是否需要 DSR/DCD 待 P10 实机确认 |
| D-05 | WS2812 引脚 | DevKitC-1 v1.0 为 GPIO48，v1.1 为 GPIO38；以实际板子丝印和日志为准 |
| D-06 | DB25 线序 | Liberty Freedom 100 的连接器性别、完整线序待实测（需求 R-01） |
| D-07 | 隔离 / ESD | 当前未加隔离；长线、工业环境或不同电源供电时建议隔离收发器 + SMBJ15CA |
| D-08 | 电源方案 | 峰值约 1 W 耗散，长时间满负载建议把 AMS1117 换成 Buck |

---

## 10. 变更记录

| 版本 | 日期 | 说明 |
|---|---|---|
| v1.0 | 2026-12-01 | 首版：汇总 ESP32-S3 GPIO 分配、UART0/UART1 数据流、AMS1117/CH340/MAX3232/WS2812 连线、器件规格、电源预算与检查表 |
