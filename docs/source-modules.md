# ESPSerialSSH 模块代码说明

本文按模块说明最终固件（P14，基线 P12 `7721fe3` 加 P13/P14 修复）的代码职责、关键接口、依赖关系和数据流。只描述产品固件实际使用的模块；测试文件和临时脚本不在这里展开。

## 1. 阅读约定

- 所有路径相对于仓库根目录。
- 源文件位于 `firmware/main/`。
- “纯 C 模块”指不包含 ESP-IDF 头文件、可在 PC 上用 C99 编译和单测的代码。
- “端口层”指把纯逻辑模块绑定到 UART、NVS、Wi-Fi、libssh2 等 ESP-IDF 资源的代码。

## 2. 系统架构

```text
                    ┌────────────────────────────────────────────┐
                    │                app_main (main.c)           │
                    │  启动、配置加载、模式选择、心跳、救援扫描  │
                    └───────┬───────────┬───────────┬────────────┘
                            │           │           │
             ┌──────────────▼──┐  ┌─────▼─────┐  ┌──▼─────────────┐
             │  config / NVS   │  │  menu     │  │ ssh_session    │
             │  config.c       │  │  menu.c   │  │ ssh_client.c   │
             │  config_store.c │  │  menu_port│  │ ssh_util.c     │
             └─────────────────┘  └─────┬─────┘  └──┬─────────────┘
                                        │           │
                    ┌───────────────────▼───────────▼────────────┐
                    │        terminal_uart.c (UART1 + rings)      │
                    └───────────────────┬────────────────────────┘
                                        │
                    ┌───────────────────▼────────────────────────┐
                    │ MAX3232 → Liberty Freedom 100 (RS-232)     │
                    └────────────────────────────────────────────┘

    服务器 → 终端：libssh2 → vt100.c → term_profile → uart_sink → UART1
    终端 → 服务器：UART1 → term_input.c → ssh_session TX buffer → libssh2
```

## 3. 启动流程（`main.c`）

1. `logbuf_init()` 安装日志环钩子。
2. 打印芯片、Flash、PSRAM、内部堆和复位原因。
3. `term_strap_select()` 读取 GPIO5（或 Kconfig 强制值），设置当前终端配置文件。
4. `config_store_init()` + `config_store_load()` 加载配置；无配置时使用默认值。
5. 按 `serial.*` 初始化 UART1（GPIO17/18）。
6. 初始化 WS2812 状态灯和配置按键。
7. 若上电时按键按住 2 秒：执行救援波特率扫描并请求打开菜单。
8. 可选的看门狗自测。
9. 初始化 Wi-Fi 并应用配置；初始化 libssh2。
10. 根据编译配置进入一种运行模式：
    - `CONFIG_ESPSERIALSSH_APP`：SSH shell + 按钮菜单（产品模式）
    - `CONFIG_ESPSERIALSSH_SESSION`：仅 SSH shell
    - `CONFIG_ESPSERIALSSH_UART_MENU`：仅菜单
    - `CONFIG_ESPSERIALSSH_UART_SOAK` / `UART_SELFTEST`：串口测试
    - 否则：UART1 回显
11. 主任务每 30 秒打印心跳和 UART 统计。

## 4. 任务模型

| 任务 | 创建位置 | 栈 | 优先级 | 职责 |
|---|---|---:|---:|---|
| `app_main` | ESP-IDF | 8192 | 默认 | 启动、模式分发、心跳 |
| `uart_rx` | `terminal_uart.c` | 4096 | 10 | 从 UART1 驱动读取，写入 RX 环，累计错误 |
| `uart_tx` | `terminal_uart.c` | 4096 | 10 | 从 TX 环取出并写 UART1 |
| `button` | `board_button.c` | 3072 | 5 | 10 ms 轮询、30 ms 消抖、短按/长按 |
| `led` | `board_led.c` | 3072 | 3 | 20 ms 刷新 WS2812 状态 |
| `ssh_session` | `ssh_session.c` | 8192 | 5 | 连接、轮询、双向转发、重连 |
| `menu` | `menu_port.c` | 6144 | 6 | 菜单会话、扫描轮询、LED 跟随 |
| `ssh_test` | `ssh_selftest.c` | 8192 | 5 | 可选 SSH 集成自测 |
| `wifi_soak` | `main.c` | 4096 | 5 | 可选 Wi-Fi 断线恢复浸泡 |
| `uart_echo` | `main.c` | 4096 | 9 | 无 shell/菜单时的回显模式 |
| Wi-Fi 重连定时器 | `wifi_manager.c` | — | — | `esp_timer` 单次定时，触发重连 |

并发约定：

- `ring_buffer` 是单生产者/单消费者结构；UART RX 环只有 `uart_rx` 写、会话/菜单读；TX 环只有 `uart_tx` 读。
- UART TX 的写入方在任一时刻应只有一个逻辑写者。产品模式中菜单打开时 SSH 会话被挂起，菜单和会话不会同时向终端写。
- `config_store` 内部有互斥锁，保护槽读写。
- 菜单状态只在菜单任务中修改；会话状态用 `volatile` 标志供菜单/诊断读取。

## 5. 模块详解

### 5.1 入口与平台

#### `main.c`

职责：

- 初始化日志、板级信息、配置、UART、LED、按键、Wi-Fi、SSH。
- 终端配置选择、救援波特率扫描、看门狗自测、Wi-Fi 浸泡测试。
- 根据 Kconfig 选择运行模式。

关键函数：

- `app_main()`：唯一入口。
- `load_configuration()`：加载并打印无密码摘要。
- `uart_config_from()`：把 `app_config_t.serial` 转成 `terminal_uart_config_t`。
- `rescue_sweep()`：依次以 9600/19200/38400/57600/115200 打印救援横幅。
- `button_callback()`：短按请求菜单，长按请求出厂复位确认。
- `wifi_soak_task()`：P4 断线恢复测试（仅测试配置）。

注意：`cfg` 是静态对象，菜单任务持有它的指针；菜单保存后会把新值写回该对象。

#### `ring_buffer.c` / `ring_buffer.h`

职责：单生产者/单消费者字节环。

关键接口：

- `ring_buffer_init()`：要求容量为 2 的幂。
- `ring_buffer_write()` / `ring_buffer_read()`：返回实际字节数。
- `ring_buffer_used()` / `ring_buffer_free()`：查询占用。

实现要点：生产者只写 `head`，消费者只写 `tail`，无需锁；容量用掩码取模。

#### `terminal_uart.c` / `terminal_uart.h`

职责：UART1 驱动和字节缓冲。

关键接口：

- `terminal_uart_init()`：安装驱动、配置参数和引脚、创建 RX/TX 任务。
- `terminal_uart_set_config()`：运行时改波特率/数据位/校验/停止位。
- `terminal_uart_read()` / `terminal_uart_write()`：带超时的环形缓冲读写。
- `terminal_uart_wait_tx_idle()`：等待 TX 环形缓冲清空且 UART 移位寄存器发完最后一位，用于在线上真正留出空闲间隔。
- `terminal_uart_set_loopback()`：内部回环测试。
- `terminal_uart_get_stats()`：读取累计统计。

实现要点：

- UART1，默认 GPIO17 TX / GPIO18 RX。
- RX/TX 各 4 KB 环形缓冲，驱动 RX 缓冲 2048 B，事件队列 20。
- 统计字段：`rx_bytes`、`tx_bytes`、`rx_overflow`、`tx_dropped`、`frame_errors`、`parity_errors`、`break_events`、`fifo_overflow`。
- 当前固定关闭硬件流控；配置模型中的 `flow_control` 尚未接入驱动。

#### `board_button.c` / `board_button.h`

职责：配置按键消抖和事件。

行为：

- 10 ms 轮询，30 ms 消抖。
- 按下 50–1000 ms 视为短按；按住 10 秒触发长按事件（只触发一次）。
- `board_button_is_held(gpio, ms)` 用于上电按住检测，提前松开立即返回。

#### `board_led.c` / `board_led.h`

职责：WS2812 状态灯。

状态：

| 状态 | 颜色/效果 | 含义 |
|---|---|---|
| `CONNECTING` | 蓝色慢闪 | 启动、Wi-Fi/SSH 连接中 |
| `READY` | 蓝色常亮 | 网络就绪，等待 shell |
| `SESSION` | 绿色常亮 | shell 运行中 |
| `MENU` | 黄色常亮 | 菜单打开 |
| `ERROR` | 红色慢闪 | 连接/认证失败 |
| `ACTIVITY` | 绿色快闪 900 ms | 按键反馈 |
| `OFF` | 熄灭 | 配置禁用 |

实现：`led_strip` + RMT，GPIO48，亮度 48；启动时红/绿/蓝扫描证明三通道工作。

#### `logbuf.c` / `logbuf.h`

职责：最近 32 行日志的 RAM 环，供菜单 Logs 页使用。

实现：`esp_log_set_vprintf()` 钩子捕获所有 `ESP_LOGx`，每行最长 96 字符；`logbuf_get(0, ...)` 取最新一行；`log_set_level()` 把配置的 0–3 映射到 ESP-IDF 日志级别。

### 5.2 配置与存储

#### `config.c` / `config.h`

职责：配置模型和纯逻辑。

数据结构：

- `cfg_wifi_t`：SSID、密码、DHCP、IP/掩码/网关/DNS、主机名、自动重连、省电。
- `cfg_ssh_t`：主机、端口、用户名、密码、自动连接、keepalive、连接超时、主机密钥策略、指纹、旧算法开关。
- `cfg_serial_t`：波特率、数据位、校验、停止位、流控、列/行、换行/退格/UTF-8 策略。
- `cfg_system_t`：设备名、菜单超时、日志级别、LED 开关、配置版本。

关键接口：

- `config_set_defaults()`：默认 9600 8N1、80×24、SSH 22 端口、TOFU、30 s keepalive、15 s 超时、菜单 600 s。
- `config_validate()`：逐字段校验，返回 `cfg_err_t` 和英文原因。
- `config_pack()` / `config_unpack()`：小端、带长度前缀的字符串；旧版本缺失字段回填默认值。
- `config_crc32()`：标准 CRC32。
- `config_redact()`：固定宽度遮罩，不泄露密码长度。
- `config_describe()`：无密码的一行摘要。
- `config_is_configured()`：判断是否具备自动连接的最低字段。

边界：`CONFIG_SCHEMA_VERSION` 当前为 1；修改闪存布局时必须递增并在 `config_unpack()` 中处理旧格式。

#### `config_store.c` / `config_store.h`

职责：NVS 双槽持久化。

布局：

```text
slot A / slot B:
  magic     4 B   "ESCF" little-endian (0x46435345)
  schema    2 B
  sequence  4 B
  length    2 B
  crc32     4 B   payload CRC
  payload   N B   config_pack() 结果
```

关键接口：

- `config_store_init()`：初始化 NVS 和互斥锁；NVS 版本不匹配时擦除重建。
- `config_store_load()`：选择序号最新且 magic/schema/长度/CRC 都有效的槽。
- `config_store_save()`：先校验，再写入较旧槽，序号递增。
- `config_store_factory_reset()`：擦除两个配置槽和主机密钥。
- `config_store_slot_status()` / `config_store_last_slot()`：诊断。

故障策略：一个槽损坏时使用另一个；两个都损坏时返回错误，调用方继续使用内存默认值。

### 5.3 菜单与终端交互

#### `menu.c` / `menu.h`

职责：不依赖 ESP-IDF 的菜单状态机和屏幕渲染。

数据模型：

- `menu_screen_t`：24 行、最多 132 列的字符网格 + 反显标记。
- `menu_item_t`：文本/密码/整数/布尔/枚举/动作/信息/子页。
- `menu_t`：草稿配置、已保存配置、当前页/选中项/编辑缓冲、状态行、诊断数据、扫描结果、日志行、回调。

页面：

1. Network：SSID、密码、DHCP、IP/掩码/网关/DNS、主机名、自动重连、省电、扫描。
2. SSH：主机、端口、用户名、密码、自动连接、keepalive、超时、主机密钥策略、指纹、忘记主机密钥、测试连接。
3. Serial / Terminal：波特率、数据位、校验、停止位、列数、换行、退格、UTF-8 回退。
4. System：设备名、菜单超时、日志级别、状态 LED、出厂复位、重启。
5. Diagnostics：固件、uptime、堆、PSRAM、Wi-Fi、SSH、UART 错误、VT100 统计、配置槽、终端型号。
6. Logs / Connect now / Save & exit / Discard & exit。

关键行为：

- `menu_handle_key()` 处理导航、编辑、确认、扫描、日志。
- `menu_tick()` 处理空闲超时（默认 600 s，丢弃未保存修改）。
- `menu_render()` 生成整屏网格。
- `menu_screen_diff_ex()` 只发送变化行，支持 VT100/TVI910 两种输出。
- `menu_screen_to_stream()` 用于强制整屏重绘（Ctrl+L / Ctrl+R）。

纯 C 设计使 `menu_test.c` 可以在 PC 上直接检查网格内容，不需要抓 ANSI 输出。

#### `menu_port.c`

职责：菜单的 ESP-IDF 端口层。

关键行为：

- `menu_start()` 创建菜单任务；未配置时自动打开菜单。
- `menu_request_open()` / `menu_request_factory_reset()` 供按键回调使用。
- `read_key()` 从 UART1 读取并解码 VT100/TVI910 方向键、功能键和原始字节。
- `paced_write()` 按 16 B/30 ms 写终端，避免 Freedom 100 丢字节。
- `draw()` 使用 `menu_screen_diff_ex()` 只发变化行。
- `run_menu_session()`：
  1. `ssh_session_suspend(true)` 停止 shell 输出；
  2. 初始化菜单、填充诊断和日志；
  3. 循环读键、重绘、处理扫描和超时；
  4. 退出后把草稿写回 `live_config`，必要时重新应用 Wi-Fi；
  5. 若 shell 仍在线，注入 `\r` 刷新提示符；
  6. `ssh_session_suspend(false)` 恢复。
- `update_led()` 根据会话状态更新 LED；菜单打开时由菜单控制。

### 5.4 终端协议与输入

#### `term_profile.c` / `term_profile.h`

职责：终端能力表、按键映射和序列发射器。

配置：

| 字段 | VT100 | TeleVideo 910 |
|---|---|---|
| `term` | `vt100` | `tvi910` |
| `native` | false | true |
| `has_reverse` | true | false |
| `has_el` / `has_ed` | true | true |
| `avoid_last_col` | false | true |

关键接口：`term_profile_get()`、`term_profile_active()`、`term_profile_key_special()`、`term_profile_clear/home/cup/el/ed/reverse()`。

#### `term_strap.c` / `term_strap.h`

职责：启动时选择终端配置。

- 默认读取 GPIO5：低/悬空 = VT100，高 = TeleVideo 910。
- Kconfig 可强制 VT100 或 TVI910，便于无跳线的台架测试。
- `term_strap_describe()` 生成日志/诊断用描述。

#### `term_input.c` / `term_input.h`

职责：把 Freedom 100 键盘输入翻译成标准主机序列。

映射：

| 输入 | 含义 | 输出 |
|---|---|---|
| `^K` (0x0B) | 上 | `ESC [ A` |
| `^V` (0x16) / `^J` | 下 | `ESC [ B` |
| `^H` (0x08) | 左 | `ESC [ D` |
| `^L` (0x0C) | 右 | `ESC [ C` |
| DEL (0x7F) | RUB OUT | `0x08` |
| `^A @` … `^A I` | F1–F10 宏 | xterm F1–F10 序列 |
| 其他 | — | 原样透传 |

VT100 配置下不做翻译。F 键宏的尾随 CR 会被丢弃，避免命令被提前提交。

#### `vt100.c` / `vt100.h`

职责：SSH 输出到终端的流式适配层，是整个项目最复杂的模块。

两种模式：

1. **VT100 模式**（`cfg.passthrough = false`）
   - 解析 ANSI CSI/OSC/DCS/APC/PM。
   - SGR 只保留粗体/下划线/闪烁/反显；颜色丢弃。
   - UTF-8 解码后按配置替换/丢弃/原样输出。
   - 8-bit C1 转 7-bit；DEC Special Graphics 映射。
   - 备用屏幕可配置为 `ESC[2J ESC[H`。

2. **原生 TeleVideo 910 模式**（`cfg.passthrough = true`）
   - TVI910 控制序列直接透传：`ESC =`、`ESC ]`、`ESC G`、`ESC T`、`ESC Y`、`ESC I`、`^Z`、`^H/^J/^K/^L`。
   - ANSI CSI 光标移动翻译成 `ESC = row col`，`ESC[K` → `ESC T`，`ESC[0J` → `ESC Y`，`ESC[2J` → `^Z` + home。
   - TVI910 `vpa` 的行 0–15 地址字节是 `0x20..0x2F`，直接透传；行 16–23 地址为 `'0'..'7'`，与 ANSI CSI 参数数字冲突，先记为候选（`pt_csi_vpa_candidate`），后续是空格/标点或控制字节时回退为 vpa + 文本，遇到合法 CSI 终止字节才按 CSI 翻译。配套的 `docs/tvi910.terminfo` 不声明 `hpa`/`vpa`，避免 curses 生成这些有歧义的序列。
   - 维护光标模型：`pt_row`、`pt_col`、`pt_wrap`、`pt_drop_lf`、`pt_past_bottom`、`pt_hold_cr`、`pt_hold_cell`。
   - `ESC 7/8`（DECSC/DECRC）在固件内模拟，不下发；`ESC 8` 需要移动时转成 `ESC =`。

关键接口：

- `vt100_default_config()` / `vt100_init()` / `vt100_feed()` / `vt100_flush()`。
- `vt100_hold_pending()` / `vt100_release_hold()`：底行右单元格暂存与释放。
- `vt100_get_stats()`：输入/输出字节、无效 UTF-8、丢弃序列、颜色丢弃、控制字符丢弃、备用屏幕切换。

状态机：普通文本、ESC、字符集、CSI、OSC、DCS/APC/PM、字符串内 ESC；native 模式另有 CUP/HPA/属性/OSC 消歧状态。

注意：P10/P11/P12/P13/P14 的所有 Freedom 100 特殊行为都在这里实现；修改 wrap/光标逻辑前应先跑 `vt100_test.c` 并用真机抓流回归。

#### `vt100_charset.c` / `vt100_charset.h`

职责：字符集辅助。

- 严格 UTF-8 流式解码：拒绝过长编码、代理区、截断序列；支持 `replay` 重放。
- Latin-1 重音字母转 ASCII（é→e、Ü→U、ß→ss）。
- Unicode 制表符（U+2500–U+257F）→ DEC Special Graphics。
- 无 DEC 图形的终端使用 ASCII 近似。

#### `term_probe.c` / `term_probe.h`

职责：终端校准探针。编译进固件，但只有 `CONFIG_ESPSERIALSSH_TERM_PROBE=y` 时在启动后接管 UART1，循环绘制定位、标尺、擦除、反显和自动换行图案。用于接入未知终端时人工判断能力。

### 5.5 网络与 SSH

#### `wifi_util.c` / `wifi_util.h`

职责：Wi-Fi 纯逻辑辅助。

- `wifi_backoff_delay()`：5、10、30、60、60… 秒。
- `wifi_reason_is_auth_failure()`：判断是否应停止重试。
- `wifi_reason_text()` / `wifi_auth_name()`：诊断文本。
- `wifi_rssi_bars()`：0–4 格信号。
- `wifi_sort_scan()`：按信号强度排序。

#### `wifi_manager.c` / `wifi_manager.h`

职责：ESP-IDF STA 管理。

关键接口：

- `wifi_manager_init()`：初始化 netif、事件循环、Wi-Fi 驱动和重连定时器。
- `wifi_manager_apply()`：应用主机名、DHCP/静态地址、SSID/密码并开始连接。
- `wifi_manager_scan_start()` / `wifi_manager_scan_get()`：异步扫描。
- `wifi_manager_get_status()`：状态、IP、RSSI、重连次数、错误。
- `wifi_manager_set_power_save()` / `wifi_manager_disconnect()`。

行为：

- 事件驱动更新状态；连接成功后更新 IP/RSSI。
- 断开时按退避表安排 `esp_timer` 重连。
- 认证失败进入 `FAILED` 并停止重试。
- 静态地址时配置 netif 的 IP/掩码/网关/DNS。

#### `ssh_util.c` / `ssh_util.h`

职责：SSH 纯逻辑。

- `ssh_err_text()`：错误码到英文文本。
- `ssh_base64_encode()`：标准 base64。
- `ssh_fingerprint_format()`：`SHA256:<base64>`。
- `ssh_hostkey_check()`：严格/TOFU/关闭三种策略的决策。

#### `ssh_client.c` / `ssh_client.h`

职责：libssh2 封装。

流程：

1. 检查 host/username 是否配置。
2. `getaddrinfo()` 解析 IPv4。
3. 非阻塞 `connect()` + `select()` 超时。
4. `libssh2_session_init()`、阻塞握手、设置超时。
5. 读取主机密钥，计算 SHA256 指纹，按策略与 NVS 中保存的值比较。
6. 密码认证；失败后尝试 keyboard-interactive。
7. 保存新 TOFU 主机密钥。
8. 提供 `ssh_client_exec()` 执行命令（stdout+stderr、退出码）。
9. `ssh_client_close()` 清理通道/会话/socket。

其他接口：`ssh_client_forget_hostkey()`、`ssh_client_stored_fingerprint()`、`ssh_client_session_handle()`、`ssh_client_socket_handle()`、`ssh_client_set_nonblocking()`。

主机密钥存储：NVS namespace `hostkeys`，键 `server`，值为 `host:port|fingerprint`。

#### `ssh_session.c` / `ssh_session.h`

职责：交互式 shell 会话。

打开流程：

1. `ssh_client_open()`。
2. `libssh2_channel_open_session()`。
3. 按终端配置请求 PTY：VT100 使用 `serial.columns/rows`，TVI910 使用 profile 的 80×24；`TERM` 分别为 `vt100` / `tvi910`。
4. `terminal_uart_flush()` 清掉连接前的杂字节。
5. 请求 shell。
6. 初始化 `vt100_t`（profile 决定 passthrough）和 `term_input_t`。
7. 切换为非阻塞。

轮询 `ssh_session_poll()`：

- 服务器 → 终端：`libssh2_channel_read()` → `vt100_feed()` → `uart_sink()`。
- `uart_sink()` 按 32 B 分块写 UART1，每块先用 `terminal_uart_wait_tx_idle()` 等它真正发完（TX 环清空且 UART TX done），再空闲 15 ms，在线路上形成真实的 15 ms 间隔，防止 Freedom 100 丢字节。仅调用 `terminal_uart_write()` 后 `vTaskDelay()` 只是写入 4 KB TX 环，线路仍连续 9600 baud 发送，不会产生间隔。
- 底行右单元格暂存超过 60 ms 且没有后续数据时，`vt100_release_hold()` 释放。
- 终端 → 服务器：`terminal_uart_read()` → `term_input_feed()` → 1 KB TX 缓冲 → `libssh2_channel_write()`。
- keepalive 按配置调用 `libssh2_keepalive_send()`。
- 通道 EOF 返回 -4。

挂起/恢复：

- `ssh_session_suspend(true)` 后不读取通道，服务器窗口形成背压，不丢数据。
- 菜单退出时 `ssh_session_inject("\r", 1)` 请求新提示符，再恢复读取。

任务与重连：

- `ssh_session_start()` 创建 `ssh_session` 任务。
- 启动时最多等待 Wi-Fi 连接 60 秒。
- 未配置时每 2 秒重试。
- 认证失败、主机密钥不匹配、主机密钥未知（严格策略）时停止重试，直到 SSH 配置变化。
- 其他错误按 5/10/30/60 秒退避重连。
- 断开时向终端输出 `[disconnected]`，2 秒后重试。

### 5.6 诊断与测试模块

#### `uart_selftest.c` / `uart_selftest.h`

职责：启动时 TTL 回环自检。依次测试 9600/19200/38400/57600/115200 8N1 和 9600 7E1，发送确定性伪随机模式并逐字节校验。需要 GPIO17↔GPIO18 短接；无外部回环时可切换内部回环。

#### `uart_soak.c` / `uart_soak.h`

职责：持续回环浸泡。按传入波特率列表，每个速率运行 `CONFIG_ESPSERIALSSH_SOAK_SECONDS` 秒，统计吞吐和 mismatch，每 30 秒打印进度。

#### `ssh_selftest.c` / `ssh_selftest.h`

职责：可选的 SSH 集成自测（`CONFIG_ESPSERIALSSH_SSH_SELFTEST`）。覆盖握手、TOFU、密码认证、`uptime`、错误密码、DNS 失败、超时、主机密钥不匹配和多次连接循环。默认不编译进产品模式。

## 6. 端到端数据路径

### 6.1 服务器输出 → Freedom 100

```text
libssh2_channel_read
  → ssh_session_poll
  → vt100_feed (VT100 过滤 / TVI910 原生透传 + 光标模型)
  → uart_sink (32 B 分块, 15 ms 间隔)
  → terminal_uart_write (TX 环)
  → uart_tx 任务
  → UART1 GPIO17
  → MAX3232
  → Freedom 100
```

### 6.2 Freedom 100 键盘 → 服务器

```text
Freedom 100 键盘
  → UART1 GPIO18
  → uart_rx 任务 (RX 环)
  → ssh_session_poll / terminal_uart_read
  → term_input_feed (方向键、F1–F10、RUB OUT)
  → 1 KB TX 缓冲
  → libssh2_channel_write
```

### 6.3 菜单

```text
按键短按
  → board_button 任务
  → menu_request_open
  → menu 任务
  → ssh_session_suspend(true)
  → read_key (UART1)
  → menu_handle_key / menu_render
  → menu_screen_diff_ex
  → paced_write (16 B / 30 ms)
  → UART1
退出
  → 保存配置 (config_store_save)
  → 必要时 wifi_manager_apply
  → ssh_session_inject("\r")
  → ssh_session_suspend(false)
```

### 6.4 配置保存

```text
菜单编辑
  → config_validate
  → config_pack
  → config_crc32
  → config_store_save
  → 写入较旧 NVS 槽 (cfg_a / cfg_b)
  → 序号递增
```

## 7. 编译配置（Kconfig）

`firmware/main/Kconfig.projbuild` 中的主要选项：

| 选项 | 默认 | 作用 |
|---|---|---|
| `ESPSERIALSSH_UART_TX_GPIO` | 17 | 终端 UART TX |
| `ESPSERIALSSH_UART_RX_GPIO` | 18 | 终端 UART RX |
| `ESPSERIALSSH_UART_BAUD` | 9600 | 终端默认波特率 |
| `ESPSERIALSSH_BUTTON_GPIO` | 4 | 配置按键 |
| `ESPSERIALSSH_LED_GPIO` | 48 | WS2812 数据脚，-1 禁用 |
| `ESPSERIALSSH_TERM_PROFILE_*` | strap | 终端型号来源 |
| `ESPSERIALSSH_TERM_PROFILE_GPIO` | 5 | 终端型号选择脚 |
| `ESPSERIALSSH_APP` | n | 产品模式：shell + 菜单 |
| `ESPSERIALSSH_SESSION` | n | 仅 shell |
| `ESPSERIALSSH_UART_MENU` | n | 仅菜单 |
| `ESPSERIALSSH_WIFI` | y | 启用 Wi-Fi |
| `ESPSERIALSSH_UART_SELFTEST` | y | 启动回环自检 |
| `ESPSERIALSSH_UART_SOAK` | n | 持续浸泡 |
| `ESPSERIALSSH_CONFIG_SELFTEST` | n | 配置测试（破坏性） |
| `ESPSERIALSSH_MENU_SELFTEST` | n | 菜单/Wi-Fi/VT100/SSH/终端测试 |
| `ESPSERIALSSH_SSH_SELFTEST` | n | SSH 集成测试 |
| `ESPSERIALSSH_WIFI_SOAK` | n | Wi-Fi 断线恢复测试 |
| `ESPSERIALSSH_TERM_PROBE` | n | 终端校准探针 |
| `ESPSERIALSSH_WDT_SELFTEST` | n | 看门狗自测 |

产品构建使用 `firmware/sdkconfig.app`，它关闭自检/浸泡/菜单模式并打开 `APP=y`。

## 8. 测试映射

| 测试文件 | 覆盖模块 | 运行环境 |
|---|---|---|
| `vt100_test.c` | `vt100`、字符集、native 透传、wrap/光标 | PC / 设备 |
| `term_profile_test.c` | 终端配置、序列发射器 | PC / 设备 |
| `term_input_test.c` | 方向键、F 键翻译 | PC / 设备 |
| `menu_test.c` | 菜单状态机、渲染、差分 | PC / 设备 |
| `config_test.c` | 配置模型、序列化、校验 | PC / 设备 |
| `wifi_test.c` | 退避、原因文本、RSSI、扫描排序 | PC / 设备 |
| `ssh_test.c` | base64、指纹、TOFU、错误文本 | PC / 设备 |
| `ssh_selftest.c` | SSH 端到端集成 | 设备 + 服务器 |

测试文件只在对应 Kconfig 打开时编译，不进入产品二进制。

## 9. 扩展指南

- **新增终端型号**：在 `term_profile.c` 增加 profile，补 `term_profile_*` 发射器；若需要原生透传，在 `vt100.c` 增加对应状态和光标规则，并先在 `term_probe` 上验证。
- **新增菜单项**：在 `menu.c` 的页面表增加 `menu_item_t`，选择正确的 `offsetof`/类型/范围；保存逻辑由 `config_store_save()` 统一处理。
- **新增配置字段**：修改 `app_config_t`，递增 `CONFIG_SCHEMA_VERSION`，在 `config_pack/unpack` 中处理新旧格式，补 `config_test.c`。
- **新增 SSH 功能**：纯逻辑放 `ssh_util.c`，ESP-IDF/libssh2 相关放 `ssh_client.c`；会话层只负责转发和重连。
- **新增诊断项**：在 `menu_diag_t` 加字段，`menu_port.c` 的 `fill_diagnostics()` 填充，`menu_info_t` 加枚举并渲染。

## 10. 维护注意事项

1. 修改 `vt100.c` 的 native 光标模型后，必须同时跑宿主测试和真机抓流；很多行为是 Freedom 100 特有的，不能按标准 VT100 推断。
2. 修改 UART 输出节奏（分块大小/间隔）会影响 Freedom 100 是否丢字节，需实机回归。
3. 菜单和 SSH 会话共享 UART1，菜单打开前必须先挂起会话；不要在菜单打开时从会话写终端。
4. 配置密码只应通过 `config_redact()`/`config_describe()` 输出，禁止直接打印 `app_config_t`。
5. 终端型号 strap 在启动时只读一次；运行中改变跳线需要重启。
6. 产品构建不要打开 `CONFIG_ESPSERIALSSH_CONFIG_SELFTEST`，它会擦除配置。
