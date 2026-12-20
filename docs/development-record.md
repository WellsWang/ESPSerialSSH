# ESPSerialSSH 开发记录（P0–P14）

本文整理 ESPSerialSSH 从工程初始化到当前版本的开发过程、关键决策、缺陷根因和验证结果。它是开发历史的主记录；模块实现细节见 `docs/source-modules.md`，源码目录见 `docs/source-tree.md`，发布清单见 `docs/release-manifest.md`。

- 记录日期：2026-12-03（P0–P12），2026-12-20 增补 P13、P14，2026-12-21 发布
- 代码基线：`7721fe3`（P12）；P13/P14 为本次 P14 发布内容
- 目标硬件：ESP32-S3-DevKitC-1 N16R8 + MAX3232 + Liberty Freedom 100（TeleVideo 910 兼容）
- 固件框架：ESP-IDF v5.5.6

## 1. 项目目标

把一台只有 RS-232 串口的 Liberty Freedom 100 终端接入现代 SSH 服务器：

1. ESP32-S3 通过 Wi-Fi 连接网络。
2. 固件作为 SSH 客户端登录服务器，申请 PTY 并打开交互式 shell。
3. 终端串口（UART1，9600 8N1）与 SSH 通道双向桥接。
4. 远端输出先经过终端适配层，再发给 Freedom 100；键盘输入按终端型号翻译后发往服务器。
5. 没有网络或配置错误时，通过终端上的文本菜单完成 Wi-Fi、SSH、串口和系统设置。

最终产品形态是“串口终端到 SSH 的硬件网关”，不是 PC 上的串口转发软件。

## 2. 最终系统概览

```text
Liberty Freedom 100
  │  RS-232 (DB25, 9600 8N1)
  ▼
MAX3232
  │  TTL UART1: TX=GPIO17, RX=GPIO18
  ▼
ESP32-S3-DevKitC-1 N16R8
  │  Wi-Fi STA
  ▼
SSH server (OpenSSH, password auth, PTY)
```

主要板级资源：

| 功能 | GPIO | 说明 |
|---|---|---|
| 终端 UART TX | 17 | UART1 → MAX3232 T1IN |
| 终端 UART RX | 18 | MAX3232 R1OUT → UART1 |
| 配置按键 | 4 | 低有效，内部上拉 |
| WS2812 状态灯 | 48 | 板载 RGB LED；`-1` 可禁用 |
| 终端型号选择 | 5 | 低/悬空 = VT100，接 3V3 = TeleVideo 910 |
| 调试控制台 | 43/44 | UART0，经板载 CH343 的 COM 口 |

## 3. 阶段时间线

| 阶段 | 日期 | 提交 | 主题 |
|---|---|---|---|
| P0 | 2026-11-04 | `b2ef614`、`e7da1b0` | ESP-IDF 工程骨架、libssh2 依赖、板级 bring-up |
| P1 | 2026-11-04 ~ 11-27 | `f9eb0a5` … `de368bb` | UART1、环形缓冲、回环/浸泡测试、按键、LED、MAX3232 |
| P2 | 2026-11-27 | `1494646` | 配置模型、校验、序列化、双槽 NVS |
| P3 | 2026-11-27 | `17192f0`、`e7df88a` | ASCII 文本菜单、差异化刷新 |
| P4 | 2026-11-27 | `2d8ee5a` | Wi-Fi 站点管理、扫描、重连退避 |
| P5 | 2026-11-27 | `0c5968e` | 流式 VT100 适配层、UTF-8/字符集 |
| P6 | 2026-11-27 | `6c79f9e` | SSH 客户端、TOFU 主机密钥、认证、命令执行 |
| P7 | 2026-11-27 | `3337c6f` | 交互式 shell、PTY、UART 双向桥接 |
| P8 | 2026-11-27 | `b0fa7b2` | 应用模式、菜单挂起/恢复、LED 状态 |
| P9 | 2026-11-28 | `7b4c140` | 日志环、诊断页、指纹页、救援波特率扫描、看门狗 |
| P10 | 2026-11-28 ~ 12-01 | 20 个提交 | TeleVideo 910/Freedom 100 真机适配与稳定性 |
| P11 | 2026-12-01 | `e77dc93` | 去掉 ESC G 反显，修复尾字节被当文字打印 |
| P12 | 2026-12-03 | `7721fe3` | 模拟 DECSC/DECRC，修复 apt 前端二次输出 |
| P13 | 2026-12-20 | `7721fe3` 后 P14 发布 | 修复 native vpa 行 16–23 与 ANSI CSI 的歧义；terminfo 去掉 hpa/vpa |
| P14 | 2026-12-20 | `7721fe3` 后 P14 发布 | 修复终端 TX 分块节流未真正留出线路间隔（termtris LEVEL 行偶发错乱） |

## 4. 分阶段记录

### P0：工具链与硬件 bring-up

目标：确认 ESP-IDF v5.5.6、ESP32-S3-N16R8、16 MB Flash、8 MB 八线 PSRAM 和 libssh2 组件可用。

完成内容：

- 建立 ESP-IDF 工程，目标 `esp32s3`，自定义 16 MB 分区表。
- 控制台使用 UART0（GPIO43/44，板载 CH343），终端 UART 独立为 UART1，避免调试日志污染终端。
- 引入 `skuodi/libssh2_esp` 1.1.0 和 `espressif/led_strip` 3.x。

验证：串口日志确认 16 MB Flash、8 MB PSRAM、PSRAM 内存测试通过，心跳正常。

### P1：UART、RS-232 与板级外设

目标：把 UART1、MAX3232、按键和 WS2812 全部验证到可长期运行。

完成内容：

- UART1 驱动：4 KB RX/TX 环形缓冲、独立收发任务、错误计数（溢出、帧错、奇偶、break、FIFO）。
- 回环自检与 10 分钟持续浸泡测试。
- MAX3232 电平转换、DB25 接线和热插拔测试。
- 按键消抖、短按/10 秒长按、上电按住检测。
- WS2812 状态灯和上电 RGB 扫描。

验证结果：

- 回环：9600 ~ 115200 全部 PASS，9600 约 950 B/s，115200 约 11.2 KB/s。
- 10 分钟浸泡：9600 发送 570,368 B、115200 发送 6,678,528 B，mismatch=0。
- MAX3232 端到端：2048 B 回环 0 错；30 秒 29,440 B 发送、28,733 B 接收、0 错。
- 热插拔：连接 914 B/s → 拔出 0 B/s → 重新插入 968 B/s，设备 uptime 连续、无复位。
- 按键和 LED 行为全部通过实机观察确认。

### P2：配置模型与 NVS 双槽存储

目标：所有 Wi-Fi、SSH、串口和系统参数可保存、校验、迁移，并能在掉电写坏时恢复。

完成内容：

- `config.c`：不依赖 ESP-IDF 的配置结构、默认值、字段校验、按小端打包/解包、CRC32、密钥遮罩、配置摘要。
- `config_store.c`：NVS 两个槽 `cfg_a`/`cfg_b` 交替写入；每槽 16 字节头（magic、schema、sequence、payload 长度、payload CRC32）；加载时选择序号最新且校验通过的槽。
- 掉电或写入损坏时自动回退到另一个槽；两个槽都坏时返回明确错误。
- 出厂复位清除配置和已保存的主机密钥。

验证：设备端 115 项断言全部通过；PC 端纯逻辑测试 69 项全部通过。

### P3：ASCII 文本菜单

目标：在没有 Web 界面和手机 App 的前提下，用 80×24 字符终端完成全部配置。

完成内容：

- `menu.c`：固定 24×132 字符网格、五个配置页加主菜单、编辑/确认/扫描/日志状态机、字段校验、空闲超时丢弃未保存修改。
- `menu_port.c`：绑定 UART1、配置存储、按键、Wi-Fi 扫描和 SSH 测试；输出按 16 B/30 ms 节流，适配 Freedom 100 接收能力。
- 只发送发生变化的行；一次选择移动从 1694 B 降到约 81 B。
- 支持 Ctrl+L（VT100）或 Ctrl+R（TVI910）强制整屏重绘。

菜单页：Network、SSH、Serial/Terminal、System、Diagnostics，以及 Logs、Connect now、Save & exit、Discard & exit。

验证：菜单单元测试最终 130 项全部通过；实机菜单在 80×24 与 132×24 下均可用。

### P4：Wi-Fi 站点管理

目标：可靠的 STA 连接、扫描和断线恢复。

完成内容：

- `wifi_manager.c`：SSID/密码、开放/WPA2/WPA3、DHCP/静态地址、主机名、扫描、状态查询、功耗控制。
- 断线重连退避 5/10/30/60 秒；认证失败停止重试，等待用户修改配置。
- `wifi_util.c`：退避表、断开原因文本、认证方式名称、RSSI 格数、扫描结果排序，全部可在 PC 上单测。

验证：

- 实机连接 WellsWifi，DHCP 获得地址，扫描到 16 个网络。
- 人为断开后 6.5 秒恢复；连续第二次断开后按 5 s → 10 s 退避，18.5 秒恢复。
- 错误密码进入 `failed` 状态并给出明确错误，不持续重试。

### P5：VT100 适配层

目标：把任意 SSH 输出变成 Freedom 100 能安全显示的 7-bit 流。

完成内容：

- 流式状态机，无动态内存、无屏幕缓冲。
- 支持的 SGR（粗体、下划线、闪烁、反显）透传；颜色和未知序列丢弃。
- OSC/DCS/APC/PM 负载完全吞掉；8-bit C1 转成 7-bit。
- 严格 UTF-8 解码；Latin-1 重音降级为 ASCII；CJK/emoji 替换或丢弃；制表符映射到 DEC Special Graphics。
- 备用屏幕、换行、退格策略可配置。

验证：PC 端最终 191 项断言通过，包含随机输入模糊测试和 8 MiB 吞吐测试。

### P6：SSH 客户端

目标：完成从 DNS 到认证、命令执行和主机密钥管理的全链路。

完成内容：

- `ssh_client.c`：非阻塞 DNS/TCP 连接加超时、libssh2 握手、SHA256 主机密钥指纹、TOFU 存储到 NVS、密码认证、keyboard-interactive 回退、命令执行、keepalive、错误映射。
- `ssh_util.c`：base64、指纹格式化、TOFU 策略判断、错误文本，纯 C 可单测。
- 主机密钥不匹配时阻止连接并显示双方指纹；未知主机按 TOFU 首次保存。

验证：对 Ubuntu OpenSSH 服务器完成握手、认证和 `uptime`；50 次连接/断开循环 0 失败，堆内存 205 → 198 KB（差值 6376 B）。错误密码、DNS 失败、超时、主机密钥变化均按预期失败。

### P7：交互式 shell

目标：让 Freedom 100 像本地终端一样使用远端 shell。

完成内容：

- `ssh_session.c`：申请 PTY（VT100 80×24，或 TVI910 配置尺寸），打开 shell，双向转发。
- 服务器 → 终端：经过 P5/P10 的适配层；终端 → 服务器：经过 `term_input.c` 的按键翻译。
- 1 KB 发送缓冲；10 ms 轮询；支持 Ctrl+C 等控制字符。
- 断线后按 5/10/30/60 秒退避重连；认证或主机密钥错误时停止重试。

验证：`TERM=vt100`、PTY 24×80、Ctrl+C 中断均通过；吞吐 20,023 B / 20.9 s（约 956 B/s，接近 9600 串口上限）。

### P8：应用模式与会话挂起

目标：把 shell、菜单、按键和 LED 组合成最终产品行为。

完成内容：

- 启动：Wi-Fi → SSH → shell；LED 蓝色闪烁 → 绿色常亮。
- 短按：挂起 shell 转发，打开菜单，LED 黄色；退出菜单后注入换行刷新提示符并恢复转发。
- 长按 10 秒：直接打开出厂复位确认。
- 上电按住：启动救援波特率扫描并打开菜单。
- 挂起期间不读取 SSH 通道，由服务器窗口施加背压，不丢数据、不需要大缓冲。

验证：菜单打开/关闭时 SSH 连接保持；挂起/恢复后 shell 提示符正常返回；LED 状态与文档一致。

### P9：诊断与恢复

目标：现场可观测、可恢复。

完成内容：

- `logbuf.c`：通过 `esp_log_set_vprintf()` 捕获最近 32 行日志，菜单中可滚动查看和清空。
- 诊断页：固件版本、uptime、堆、PSRAM、Wi-Fi 状态/IP/RSSI/重连次数、SSH 会话与字节数、UART1 错误、VT100 过滤计数、配置槽、终端型号。
- SSH 页显示已保存主机密钥指纹，可忘记。
- 启动日志记录复位原因。
- 任务看门狗 10 秒，挂死任务触发 panic 重启。
- 上电按住按键时依次以 9600/19200/38400/57600/115200 打印救援横幅，帮助未知波特率的终端重新接入。
- 日志级别可在菜单中设置为 error/warn/info/debug。

验证：看门狗自测在第二次启动报告 `previous boot was a task watchdog reset: PASS`；救援扫描在实机串口可见。

### P10：TeleVideo 910 / Freedom 100 真机适配

这一阶段最长，原因是一台 1980 年代的终端并不完全遵循现代 ANSI/VT100 假设。固件最终同时支持两种终端配置文件：

| 配置 | TERM | 行为 |
|---|---|---|
| VT100 | `vt100` | ANSI 流经 `vt100.c` 过滤/降级 |
| TeleVideo 910 | `tvi910` | 原生 TVI910 控制序列透传，ANSI 光标移动翻译为 TVI910 原语 |

P10 的主要修复按时间顺序：

| 提交 | 问题 | 修复 |
|---|---|---|
| `9af1176` | 需要区分 VT100 与 Freedom 100 | 增加终端配置文件、GPIO5 选择、native 模式 |
| `c0d2fca` | 远端颜色/CSI 在 TVI910 上变成乱码 | native 透传中吞掉 ANSI CSI/OSC |
| `3a9b96f` | Freedom 100 接收突发数据会丢字节 | 输出按 32 B 分块、块间 15 ms 间隔 |
| `8e49fa7` | 菜单重绘过大、打开后可能花屏 | 缩小重绘、打开后自愈、增加终端探针 |
| `60a8c8c` | 菜单二次自动重绘、分隔线过长 | 去掉二次重绘、缩短分隔线、16 B/30 ms 节流 |
| `0437de3` | top/vim 等全屏程序依赖 ANSI 光标移动 | 用跟踪光标模型把 CSI 移动翻译成 `ESC =` 绝对定位 |
| `c6cc90f` | 原生 TVI910 控制集未完全遵循 | 支持 `ESC =/]/G/T/Y/I`、`^Z`、ADM-3A 方向键 |
| `05fc656` | 多位 OSC 命令被误当文本 | 缓存最多 4 位数字，由后续字节判定 |
| `418778e` | 菜单方向键解码错误 | 修正解码并显示未映射按键的原始字节 |
| `e6957b3` | 该键盘的下箭头是 `^V` | `0x16` 映射为光标下移 |
| `26b6038` | F1–F10 宏被 shell 当成字母+回车 | 把 `^A@`…`^AI` 翻译成 xterm 功能键序列 |
| `42b7b71` | 菜单无法确认 F 键识别 | 状态行显示已识别的 F 键 |
| `72cd7af` | 方向键在 shell 中显示控制字符 | 把 `^K/^V/^H/^L` 翻译成标准 CSI 方向键 |
| `b97677e` | 满宽输出触发额外换行/滚屏 | 行尾裁剪到最后一列 |
| `a1d8c74` | 只删换行导致文字丢失 | 末列换行后只丢 LF，保留文字 |
| `57d053c` | 底行 CR 触发滚屏 | 把 910 的换行建模为“CR 时触发 pending wrap” |
| `718ea2e` | 裁剪字符会丢内容 | 只暂存底行 wrap CR，不裁剪字符 |
| `fc12240` | top 寻址屏幕下方“幻影行”导致滚屏 | 越界地址进入 off-screen 状态，丢弃无效 CR/LF/EL |
| `34898c2` | `ESC T` 触发底行 wrap 造成 top 真滚屏 | 在特定帧尾丢弃触发换行的 `ESC T` |
| `5326a66` | 910 写底行右单元格会立即滚屏 | 暂存底行右单元格，由后续字节判断是填充还是真实输出 |
| `b334cde` | 满宽原地重绘仍会滚屏 | 区分帧尾与真实换行，apt/dpkg 文本可读 |

这一阶段的经验是：不能只用“标准 VT100”模型推断 Freedom 100。固件里保留了针对该机型的显式光标/换行模型，并用实机抓流逐字节验证。相关 terminfo 文件为 `docs/tvi910.terminfo`。

### P11：去掉 ESC G 反显

现象：某些程序使用 `ESC G` 设置字符属性时，Freedom 100 会把属性序列的尾字节当作普通文字打印出来。

根因：该机型不按标准方式消费 `ESC G <attr>`。

修复（`e77dc93`）：

- `vt100.c` 在 native 透传中吞掉 `ESC G` 及其后一个字节。
- SGR 反显（`ESC[7m`）对该配置不再透传，`term_profile` 的 `has_reverse` 设为 `false`。
- `docs/tvi910.terminfo` 删除 `smso`/`rmso`，避免 ncurses 再发反显序列。

验证：apt-get 交互式 remove/install 完整抓流 24,359 字节，ESC 字节数为 0，终端不再出现属性尾字节。

### P12：模拟 DECSC/DECRC，修复 apt 前端二次输出

现象：`apt`（前端，不是 `apt-get`）安装时输出先正常出现一遍，结束后又重复一遍，并夹带空格和 `^_`，文本错位。`apt-get` 不受影响。

定位过程：

1. 抓取 apt 前端输出 22,713 字节，统计到 `ESC 7` 7 次、`ESC 8` 7 次、`ESC =` 7 次；apt-get 对照流 0 个 ESC。
2. 字节级检查确认流内容没有重复：`Unpacking`/`Setting up`/`Selecting`/`Fetched` 各出现一次。
3. 结合 TeleVideo TVI-912/920 手册：`ESC 7` 是 “Send Page All”，终端会把整屏发回主机，行尾使用 US（0x1F），显示为 `^_`。
4. 结论：apt 前端用 `ESC 7/8` 画进度条；Freedom 100 把它解释为“发送整屏”；整屏数据经 pty 回显后再次显示，形成第二次输出。

修复（`7721fe3`）：

- 在 native 透传的光标模型中模拟 DECSC/DECRC，`ESC 7/8` 不再发给 Freedom 100。
- `ESC 7`：只记录当前光标位置，不输出任何字节。
- `ESC 8`：如果光标没有移动、也没有待触发的 wrap，则不输出；否则转换成绝对定位 `ESC = row col`，恢复到保存位置。
- 新增 4 组宿主测试：单独保存、原地保存+恢复、移动后恢复、无保存直接恢复。

验证：

- 宿主测试全部通过（vt100 191、term_profile 31、term_input 34、menu 130）。
- 实机重新抓取 apt 前端 remove + install btop 完整流 24,341 字节：`ESC 7`=0、`ESC 8`=0、US(0x1F)=0；`Unpacking`/`Setting up`/`Selecting`/`Fetched` 各 1 次；最终 `btop 1.4.6-2` 安装成功。
- 用户实机目视确认 apt 安装界面不再重复输出、无 `^_`、无空格错位。

### P13：修复 TVI910 `vpa` 行 16–23 被误判为 ANSI CSI（termtris 消行后花屏）

现象：真机运行 `termtris/termtris.py` 时，消行重绘后画面残留 `=4N`/`=5B` 等文字，棋盘与模型错位。

定位过程：

1. COM3 抓取的原始字节流中出现缺失 ESC 的 `=5B`，同时串口统计 `tx_drop=0`、`rx_ovf=0`、`frame=0`，排除 UART 丢字节和线路问题。
2. 服务器侧同一帧的 curses 原始输出为 `ESC = 3 >` 后接 `ESC [ 4`（12 个空格）再接 `ESC = 5 B`：即 TVI910 `vpa` 到第 20 行（`'4'` = 20+32）、写 12 个空格、再 `cup`。
3. `vt100.c` 的 native CSI 解析只把 `ESC [` 后的 `0x20..0x2F`（行 0–15）当作 vpa；行 16–23 的地址字节为 `'0'..'7'`，被当成 ANSI CSI 参数字节。随后的空格被当成 CSI 中间字节，遇到下一个 `ESC` 时序列被中止并吞掉 ESC，剩余 `=5B` 作为普通文本打印，光标模型也随之错位。
4. 用宿主 `vt100.c` 回放服务器流可复现完全相同的畸形字节（输入 980 B → 输出 964 B，恰好少了 `ESC [ 4` + 12 个空格 + 下一序列的 ESC）。

修复：

- `vt100.c`：native 模式下，若 `ESC [` 后首字节为 `'0'..'7'`，暂记为 vpa 候选；遇到空格/标点等中间字节或无法继续 CSI 的控制字节时，按 vpa 输出 `ESC [ addr`，把缓冲的后续字节作为文本重放，并更新光标模型；遇到合法 CSI 终止字节仍按 ANSI CSI 翻译。
- `docs/tvi910.terminfo`：不再声明 `hpa`/`vpa`（列 16–25、行 16–23 的地址字节与 ANSI OSC/CSI 起始字节重叠），所有定位由无歧义的 `cup`（`ESC = row col`）完成；同时把误放在能力列表中间的 `#` 注释移到文件头（原文件直接 `tic` 会报错）。
- 服务器 `~/.terminfo/t/tvi910` 已用 `tic` 重新编译安装。

验证：

- 宿主 vt100 测试 200 项全部通过（新增 vpa 行 20/23、跨块、模型跟随、CSI 仍可翻译等 9 项检查）；修复后宿主回放 `o2_raw_server.bin` 与输入逐字节一致。
- 实机重新构建并烧录 `build-app`，COM6 启动进入 `TERM=tvi910 80x24`；COM3 自动试玩 termtris 14 块、消 4 行，逐块屏幕与内部模型全部一致；抓流 1,735 B 中 `ESC [`/`ESC ]` 均为 0，`ESC =` 地址全部合法，COM6 统计 `tx_drop=0`。
- 实机直接通过服务器 `printf` 注入旧式 `ESC [ 4` + 12 个空格 + `ESC = 5 B`，COM3 收到的字节完整无缺（固件回退逻辑生效）。

### P14：修复终端 TX 分块节流未生效（termtris 初始化 LEVEL 行偶发错乱）

现象：真机运行 `termtris.py` 初始化界面时，LEVEL 行偶尔出现错乱（如残留 `=...` 字样），有时又完全正常。

定位过程：

1. 连续 50 次启动 termtris，COM3 抓取服务器到终端的字节流并用屏幕模型还原：全部正确，`LEVEL      1` 与 NEXT 预览均在正确位置；宿主 `echo_stream` 回放同样逐字节一致。当前新 terminfo 下游戏流只有 `^Z`、`ESC = row col` 和可打印字符，没有 `ESC [`/`ESC ]`，故不是 P13 的 ANSI 解析问题。
2. 分析 curses 输出顺序：termtris 每帧最后绘制 NEXT 预览（位于第 6 行，即 LEVEL 行），`refresh()` 末尾会把物理光标同步到预览块末尾（如 `ESC = & a`，第 6 行第 65 列附近）。若线路丢字节恰好丢掉该定位序列的 ESC，剩余的 `= & a` 就会作为普通文本打印在 LEVEL 行上——这就是“画下一个 BLOCK”与 LEVEL 行错乱的联系。
3. 检查 P10 加入的 32 B/15 ms 分块节流：`terminal_uart_write()` 只把数据写入 4 KB TX 环形缓冲，`uart_sink()` 在入队之间 `vTaskDelay(15 ms)`，而 `uart_tx_task` 一直在以 9600 baud 连续发送，线路上并没有 15 ms 空闲间隔。用 COM3 按到达时间统计，初始帧 739–743 B 连续约 0.77 s 发完（约 960 B/s），证实节流实际上未生效，Freedom 100 在连续突发下仍会偶发丢字节。

修复：

- `terminal_uart.c/h`：新增 `terminal_uart_wait_tx_idle()`，等待 TX 环形缓冲清空、TX 任务不忙，并调用 `uart_wait_tx_done()` 确认最后一个停止位已发完；`uart_tx_task` 用 `s_tx_busy` 标记发送中状态，避免与空闲检查竞争。
- `ssh_session.c` 的 `uart_sink()`：每写 32 B 后先 `terminal_uart_wait_tx_idle()`，再 `vTaskDelay(15 ms)`，确保线路上真实出现“32 B 连续发送（约 33 ms）+ 15 ms 空闲”的节流节奏。`menu_port.c` 的 `paced_write()` 与 `term_probe.c` 的 `tx()` 同样补上 TX idle 等待。
- `vt100_test.c`：新增 LEVEL 行 NEXT 预览与帧尾光标同步字节（`ESC = & [ ...`、`ESC = & a`）在 native 透传中保持不变的回归检查。

验证：

- 宿主 vt100 测试 201 项全部通过。
- COM3 时序复测：首帧 739–743 B 用时约 1.07–1.09 s（约 683 B/s），符合 32 B@9600 + 15 ms 空闲的线速；不再是无间隔的 960 B/s 连续流。
- 修复后重复启动 termtris 20 次均正常；`play_termtris.py` 自动试玩 13 块、消 4 行，逐块屏幕与模型一致；COM6 统计 `rx_ovf=0`、`tx_drop=0`、`frame=0`。

## 5. 关键设计决策

| 决策 | 原因 |
|---|---|
| 终端 UART 使用 UART1，控制台留在 UART0 | 调试日志不能进入 Freedom 100 屏幕 |
| 配置序列化不依赖 ESP-IDF | 可在 PC 上完整单测，便于长期维护 |
| 双槽 NVS + 序号 + CRC | 掉电写坏时保留上一份可用配置 |
| 菜单渲染到字符网格再差异化发送 | 9600 波特率下整屏重绘太慢，且 Freedom 100 接收突发数据会丢字节 |
| SSH 主机密钥 TOFU + SHA256 | 无界面设备上兼顾首次可用性和后续防篡改 |
| 菜单打开时挂起 SSH 读取 | 用服务器窗口背压代替本地大缓冲，避免丢数据 |
| 原生 TVI910 透传而不是全部转 ANSI | 该终端没有 ANSI 仿真，但 ncurses 的 tvi910 terminfo 能直接工作 |
| 固件内模拟 DECSC/DECRC | `ESC 7` 在该机型上有非标准副作用（Send Page），必须在网关处拦截 |
| 输出分块节流 | Freedom 100 的串口接收器在连续高速数据下会丢字节 |
| 终端型号用 GPIO5 strap | 同一固件可驱动 VT100 仿真器和真实 TVI910，无需重编译 |

## 6. 缺陷与根因档案

| 编号 | 现象 | 根因 | 修复 |
|---|---|---|---|
| P10-wrap | 满宽行导致底行滚屏 | Freedom 100 在末列写入后立即/待触发换行，模型与真实行为不一致 | 建立显式 wrap 状态机，区分帧尾与真实换行 |
| P10-phantom | top 偶尔整体上滚一行 | top 会寻址屏幕下方一行作为填充/清除目标 | 越界地址进入 off-screen，丢弃无效控制 |
| P10-cell | top 底行右单元格触发滚屏 | 写底行最后一列立即滚屏 | 暂存右单元格，按后续字节判断丢弃或输出 |
| P10-escg | 属性序列尾字节被打印 | `ESC G` 未被终端正确消费 | 固件吞掉 `ESC G` + 属性字节，禁用反显 |
| P12-apt | apt 前端输出重复、带 `^_` 和空格 | `ESC 7` 被终端解释为 Send Page，整屏回传后经 pty 回显 | 固件模拟 DECSC/DECRC，不下发 `ESC 7/8` |
| P13-vpa | termtris 消行后画面残留 `=4N`/`=5B`，UI 错位 | 行 16–23 的 TVI910 vpa 地址 `'0'..'7'` 被当成 ANSI CSI 参数，吞掉后续 ESC | native CSI 暂存 vpa 候选并按后续字节回退；terminfo 去掉 hpa/vpa 改用 cup |
| P14-pacing | termtris 初始化时 LEVEL 行偶尔残留 `=...` 等错乱 | 32 B/15 ms 节流只延迟入队，TX 环让线路仍连续发送，Freedom 100 偶发丢字节；帧尾光标同步正好落在 LEVEL 行 | `terminal_uart_wait_tx_idle()` 等 TX 真正发完后再空闲 15 ms，菜单/会话/探针统一使用 |

## 7. 验证与测试汇总

### 7.1 宿主（PC，C99）

| 测试 | 断言数 | 结果 |
|---|---:|---|
| vt100 | 201 | PASS |
| term_profile | 31 | PASS |
| term_input | 34 | PASS |
| menu | 130 | PASS |
| config（纯逻辑） | 69 | PASS |
| wifi_util | 31 | PASS |
| ssh_util | 27 | PASS |

合计 523 项断言，0 失败（2026-12-03 复跑；2026-12-20 P14 复跑 vt100 201 项）。

### 7.2 设备端

- 配置模块设备测试（含 NVS 双槽、损坏恢复、并发、出厂复位）：115 项 PASS。
- UART 回环、10 分钟浸泡、热插拔：PASS。
- Wi-Fi 断线恢复与错误密码：PASS。
- SSH 50 次连接循环：0 失败。
- 看门狗、救援扫描：PASS。

### 7.3 真机 Freedom 100

- VT100 与 TeleVideo 910 两种配置均可用；GPIO5 选择正确。
- 菜单、shell、top、apt、apt-get、vim 等场景完成实机验证。
- P11：apt-get 抓流 0 ESC。
- P12：apt 前端抓流 0 个 `ESC 7/8`、0 个 `0x1F`，关键文本各出现一次。
- P13：termtris 实机消 4 行逐块一致，抓流 0 个 `ESC [`/`ESC ]`；旧式 `ESC [ 4` + 空格 + `ESC = 5 B` 注入字节完整通过。
- 用户目视确认 apt 安装界面正常。

## 8. 已知限制与后续工作

1. **未启用 Flash/NVS 加密**：能物理接触设备的人可以读取保存的 Wi-Fi 和 SSH 密码；设备应按“可信位置设备”管理。
2. **只支持密码认证**：尚未实现 SSH 私钥认证。
3. **单 SSH 会话**：一个设备同时只维护一个 shell。
4. **无 OTA**：分区表为 OTA 预留了空间，但当前版本不提供 OTA 升级。
5. **硬件流控未实现**：配置模型保留 `flow_control` 字段，UART 驱动当前固定关闭硬件流控。
6. **长距离 RS-232 与 DSR/DCD**：15 米线缆（P1-T14）和 Freedom 100 是否需要 DSR/DCD（P1-T13）仍待硬件验证。
7. **终端行为依赖实测模型**：P10 的 wrap/phantom/bottom-right 处理针对 Freedom 100 实测建立；接入其他 TVI910 兼容机时可能需要重新校准。
8. **F100 输入翻译针对该键盘**：方向键和 F1–F10 宏是该机型的实际编码，换成标准 VT100 键盘时应使用 VT100 配置。

## 9. 版本与依赖

| 项目 | 版本/值 |
|---|---|
| 代码基线 | `7721fe3`（P12）+ P13/P14（P14 发布） |
| ESP-IDF | v5.5.6 |
| libssh2 | `skuodi/libssh2_esp` 1.1.0 |
| LED 驱动 | `espressif/led_strip` 3.1.1 |
| 目标芯片 | ESP32-S3，rev v0.2 |
| Flash / PSRAM | 16 MB / 8 MB octal |
| 应用分区 | 4 MB factory |
| 默认终端 | 9600 8N1，80×24 |

## 10. 记录来源

- Git 提交历史（`git log --reverse`）。
- `docs/requirements.md`、`docs/development-plan.md`、`docs/test-plan.md`。
- 真机串口抓流与终端渲染脚本输出。
- 设备启动日志和各阶段测试日志（仓库根目录及 `firmware/*.log`，日志文件不进入发布包）。
- 2026-12-03 P12 宿主测试与 apt 前端抓流复测。
- 2026-12-20 P13 宿主测试、termtris 实机抓流与 COM6 统计。
- 2026-12-20 P14 宿主测试、COM3 逐字节到达时序与 termtris 实机回归。
