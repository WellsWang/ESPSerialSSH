# 固件源码目录结构

本文只说明**正确编译产品固件**所需的源码和构建文件，不包含测试文件、测试日志、临时脚本和生成目录。

产品固件的构建根目录是 `firmware/`，不是仓库根目录。

## 1. 目录树

```text
ESPSerialSSH/
├─ README.md
├─ LICENSE
├─ docs/                        项目文档（不参与编译）
├─ binary/                      预编译固件（发布用，不参与编译）
├─ pcb/                         硬件设计（EasyEDA Pro 工程、原理图、BOM、Gerber）
├─ 3Dmodel/                     外壳 3D 模型（SolidCraft 源文件与 STEP 导出件）
├─ tools/                       串口测试脚本与终端游戏
└─ firmware/                    产品固件（ESP-IDF 工程）
   ├─ CMakeLists.txt            ESP-IDF 项目入口
   ├─ partitions.csv            16 MB Flash 分区表
   ├─ sdkconfig.defaults        板级和项目默认配置
   ├─ sdkconfig.app             产品模式配置片段（必须与 defaults 一起使用）
   ├─ dependencies.lock         组件版本锁定
   └─ main/
      ├─ CMakeLists.txt         源文件列表和条件测试文件
      ├─ idf_component.yml      组件依赖声明
      ├─ Kconfig.projbuild      menuconfig 选项
      │
      ├─ main.c                 应用入口、启动流程、模式分发
      ├─ ring_buffer.c/.h       单生产者/单消费者字节环
      ├─ terminal_uart.c/.h     UART1 驱动、收发任务、统计
      ├─ board_button.c/.h      配置按键消抖和短按/长按
      ├─ board_led.c/.h         WS2812 状态灯
      ├─ logbuf.c/.h            最近 32 行日志环
      │
      ├─ config.c/.h            配置模型、校验、序列化
      ├─ config_store.c/.h      NVS 双槽持久化
      │
      ├─ menu.c/.h              ASCII 菜单状态机和屏幕渲染
      ├─ menu_port.c            菜单的 UART/配置/Wi-Fi/SSH 绑定
      │
      ├─ term_profile.c/.h      终端能力表、按键映射、序列发射器
      ├─ term_strap.c/.h        GPIO5 终端型号选择
      ├─ term_input.c/.h        Freedom 100 键盘输入翻译
      ├─ term_probe.c/.h        终端校准探针（编译进固件，默认不运行）
      ├─ vt100.c/.h             流式 VT100/TVI910 适配和光标模型
      ├─ vt100_charset.c/.h     UTF-8、Latin-1、DEC 图形字符集
      │
      ├─ wifi_util.c/.h         Wi-Fi 纯逻辑辅助
      ├─ wifi_manager.c/.h      Wi-Fi STA 管理
      ├─ ssh_util.c/.h          SSH 纯逻辑辅助
      ├─ ssh_client.c/.h        libssh2 客户端
      ├─ ssh_session.c/.h       交互式 shell、PTY、UART 桥接
      │
      ├─ uart_selftest.c/.h     启动回环自检
      └─ uart_soak.c/.h         持续回环浸泡测试
```

## 2. 构建文件说明

| 文件 | 作用 | 是否必需 |
|---|---|---|
| `firmware/CMakeLists.txt` | 调用 ESP-IDF 的 `project.cmake`，定义项目名 `espserialssh` | 必需 |
| `firmware/main/CMakeLists.txt` | 列出 23 个产品源文件；按 Kconfig 追加测试文件 | 必需 |
| `firmware/main/idf_component.yml` | 声明 `skuodi/libssh2_esp` 1.1.0、`espressif/led_strip` 3.x | 必需 |
| `firmware/main/Kconfig.projbuild` | 所有 `CONFIG_ESPSERIALSSH_*` 选项 | 必需 |
| `firmware/partitions.csv` | 16 MB Flash：NVS、PHY、4 MB factory、1 MB storage | 必需 |
| `firmware/sdkconfig.defaults` | 目标芯片、16 MB Flash、8 MB PSRAM、UART0 控制台、看门狗等 | 必需 |
| `firmware/sdkconfig.app` | 关闭回环/浸泡/菜单模式，打开 `APP=y` | 产品构建必需 |
| `firmware/dependencies.lock` | 锁定组件哈希和版本，保证可复现构建 | 推荐保留 |

说明：`sdkconfig.defaults` 单独构建时默认 `UART_SELFTEST=y`、`APP=n`，得到的是回环/回显模式，不是产品固件。产品构建必须把 `sdkconfig.app` 一起传给 `SDKCONFIG_DEFAULTS`。

## 3. 产品源文件说明

### 3.1 入口与平台

| 文件 | 说明 |
|---|---|
| `main.c` | `app_main()`：板级信息、配置加载、UART/LED/按键/Wi-Fi/SSH 初始化、运行模式选择、心跳、救援扫描、可选测试 |
| `ring_buffer.c/.h` | SPSC 字节环，容量必须是 2 的幂 |
| `terminal_uart.c/.h` | UART1（GPIO17/18）驱动、4 KB RX/TX 环、收发任务、错误统计、运行时重配置 |
| `board_button.c/.h` | GPIO4 按键，10 ms 轮询、30 ms 消抖、短按/10 秒长按、上电按住检测 |
| `board_led.c/.h` | GPIO48 WS2812，连接/就绪/会话/菜单/错误/活动状态 |
| `logbuf.c/.h` | 32 行日志环，供菜单 Logs 页和诊断使用 |

### 3.2 配置

| 文件 | 说明 |
|---|---|
| `config.c/.h` | `app_config_t`、默认值、字段校验、小端打包/解包、CRC32、密钥遮罩、配置摘要 |
| `config_store.c/.h` | NVS 双槽 `cfg_a`/`cfg_b`，16 字节头 + 序列号 + CRC，损坏回退，出厂复位 |

### 3.3 菜单

| 文件 | 说明 |
|---|---|
| `menu.c/.h` | 纯 C 菜单状态机、24×132 字符网格、五页配置、编辑/确认/扫描/日志、差分渲染 |
| `menu_port.c` | 绑定 UART1、按键、配置存储、Wi-Fi 扫描、SSH 测试；菜单打开时挂起会话 |

### 3.4 终端协议

| 文件 | 说明 |
|---|---|
| `term_profile.c/.h` | VT100/TVI910 能力表、按键映射、清屏/定位/擦除/反显发射器 |
| `term_strap.c/.h` | 启动时读 GPIO5 或 Kconfig 强制值选择终端型号 |
| `term_input.c/.h` | Freedom 100 方向键、RUB OUT、F1–F10 宏到标准序列的翻译 |
| `term_probe.c/.h` | 终端校准图案；编译进固件，`CONFIG_ESPSERIALSSH_TERM_PROBE` 打开时运行 |
| `vt100.c/.h` | 流式 ANSI 过滤；TVI910 原生透传；光标/wrap/幻影行/底行右单元格/DECSC/DECRC 模型 |
| `vt100_charset.c/.h` | 严格 UTF-8、Latin-1 降级、DEC Special Graphics/ASCII 图形映射 |

### 3.5 网络与 SSH

| 文件 | 说明 |
|---|---|
| `wifi_util.c/.h` | 重连退避、断开原因、认证方式、RSSI、扫描排序 |
| `wifi_manager.c/.h` | ESP-IDF STA、扫描、DHCP/静态 IP、主机名、重连、状态 |
| `ssh_util.c/.h` | 错误文本、base64、SHA256 指纹、TOFU 决策 |
| `ssh_client.c/.h` | DNS/TCP 超时、握手、主机密钥、密码/keyboard-interactive、命令执行、keepalive |
| `ssh_session.c/.h` | PTY、shell、双向桥接、输入翻译、挂起/恢复、重连 |

### 3.6 诊断

| 文件 | 说明 |
|---|---|
| `uart_selftest.c/.h` | 启动回环自检（9600–115200、9600 7E1） |
| `uart_soak.c/.h` | 持续回环浸泡，按配置时长运行 |

## 4. 条件编译的测试文件（不属于产品源码）

以下文件在 `firmware/main/CMakeLists.txt` 中按 Kconfig 条件追加，默认不进入产品固件：

| 文件 | 打开条件 | 用途 |
|---|---|---|
| `config_test.c` | `CONFIG_ESPSERIALSSH_CONFIG_SELFTEST` | 配置 + NVS 测试（破坏性） |
| `menu_test.c` | `CONFIG_ESPSERIALSSH_MENU_SELFTEST` | 菜单状态机/渲染测试 |
| `wifi_test.c` | 同上 | Wi-Fi 纯逻辑测试 |
| `vt100_test.c` | 同上 | VT100/字符集测试 |
| `ssh_test.c` | 同上 | SSH 纯逻辑测试 |
| `term_profile_test.c` | 同上 | 终端配置测试 |
| `term_input_test.c` | 同上 | 终端输入翻译测试 |
| `ssh_selftest.c` | `CONFIG_ESPSERIALSSH_SSH_SELFTEST` | SSH 端到端集成测试 |

这些文件可以在 PC 上用 C99 编译，或在专用测试固件中运行；不要把 `*_SELFTEST` 打开后当作产品固件发布。

## 5. 生成目录和文件（不发布）

| 路径 | 说明 |
|---|---|
| `firmware/build*/` | CMake/Ninja 构建输出、ELF、MAP、临时对象 |
| `firmware/managed_components/` | 组件管理器根据 `idf_component.yml` 下载的依赖 |
| `firmware/sdkconfig` | 当前构建生成的完整配置（由 defaults + 片段生成） |
| `firmware/*.log` | 历史测试日志，不进入源码发布包 |
| `.vscode/` | 编辑器配置 |

说明：`pcb/`、`3Dmodel/`、`binary/` 和 `tools/` 是随仓库发布的硬件/模型/预编译固件/测试工具资料，不参与产品固件编译。

## 6. 最小构建集合

只保留以下内容即可从源码编译产品固件：

```text
firmware/CMakeLists.txt
firmware/partitions.csv
firmware/sdkconfig.defaults
firmware/sdkconfig.app
firmware/dependencies.lock                 （推荐，保证组件版本）
firmware/main/CMakeLists.txt
firmware/main/idf_component.yml
firmware/main/Kconfig.projbuild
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

组件管理器会在首次构建时根据 `idf_component.yml` 和 `dependencies.lock` 自动生成 `managed_components/`，无需手工放入源码包。

## 7. 构建依赖关系

```text
firmware/CMakeLists.txt
  → ESP-IDF project.cmake
  → firmware/main/CMakeLists.txt
      → idf_component_register(SRCS ...)
      → main/idf_component.yml（组件管理器解析依赖）
      → Kconfig.projbuild（生成 CONFIG_ESPSERIALSSH_*）
      → sdkconfig.defaults + sdkconfig.app（选择产品模式）
      → partitions.csv（自定义分区表）
```

外部依赖：

- ESP-IDF v5.5.6
- `skuodi/libssh2_esp` 1.1.0
- `espressif/led_strip` 3.1.1

## 8. 验证目录是否完整

清空构建目录后执行：

```powershell
cd firmware
idf.py -B build-app -DSDKCONFIG=build-app/sdkconfig `
        -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.app" build
```

若缺少产品源文件，`main/CMakeLists.txt` 会在编译阶段报缺失文件；若缺少 `sdkconfig.app`，构建仍会成功，但得到的是默认自检/回显固件，而不是产品模式。构建完成后检查启动日志应包含：

```text
espserialssh: app mode: shell on the terminal, menu on the button
```
