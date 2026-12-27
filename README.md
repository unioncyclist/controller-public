# 桌面性能监测屏与人在感应联动控制器

本项目是一套面向开源复刻的桌面控制器：STM32F103C8T6 面板显示电脑性能，并提供 EC11 旋钮/按键、光敏自动亮度和 LD2410D 人在感应联动显示器息屏/唤醒。C# WPF 上位机从 LibreHardwareMonitor 的本地 Web 服务（`http://localhost:8085/data.json`）拉取并解析 JSON，负责音频、显示电源与游戏联动调度。可选的 Python 服务通过已验证的 HID 协议控制 MCHOSE K87S 键盘灯光。

<p align="center">
  <img src="docs/HardwareDemo.jpg" alt="硬件实物展示" width="48%">
  <img src="docs/SoftwareInterface.png" alt="WPF 上位机界面" width="48%">
</p>

**在线交互演示**：[https://unioncyclist.github.io/controller-public/](https://unioncyclist.github.io/controller-public/)（纯前端 3D 外壳、数码管、旋钮/按键与上位机联动模拟，源码位于 [`gh-pages`](https://github.com/unioncyclist/controller-public/tree/gh-pages) 分支）。

## 架构与数据流

性能数据不由 `K87SPanel` 直接做底层硬件传感器采集：它从 LibreHardwareMonitor 的本地 Web 服务拉取并解析 JSON，再通过 USB CDC 将性能帧和面板协议送到 STM32。可选的 Python 键盘服务由 `K87SPanel` 通过本地 HTTP 调用。

```text
LibreHardwareMonitor（http://localhost:8085/data.json）
        │ HTTP：拉取并解析 JSON
        ▼
C# WPF 上位机（K87SPanel/）
        │ USB CDC：性能帧与面板协议
        ▼
STM32 硬件（Program/）── USB HID 鼠标 → 主机显示唤醒

C# WPF 上位机（K87SPanel/）
        │ 本地 HTTP：127.0.0.1:47322（可选）
        ▼
Python 键盘 HID 服务（k87s.py）── USB HID（65 字节）→ MCHOSE K87S（3837:200E, MI_01）
```

CDC 双向传输性能帧、控制命令和串口日志；HID 仅提供鼠标接口用于唤醒主机显示，不提供键盘、滚轮或 LED 报告。

## 核心特性

### 硬件与固件

- **数码管性能显示**：两块 TM1680 构成 6 行 × 4 位数码管，显示 CPU/GPU 温度、CPU/GPU 占用或功耗、内存及专用显存占用率；B4 在占用率/功耗间切换，数据断流后显示 `----`。
- **旋钮、按键与光敏**：三只 EC11 分别控制音频输出设备、主音量和面板亮度；六个按键负责扬声器静音、亮度自动/手动、麦克风闭麦、显示类型切换、自动息屏和手动息屏。PA0 光敏分压提供 16 档 PWM 自动亮度，可切换手动。
- **人在感应与息屏**：LD2410D 的 `OUT` 接 PB1；B5 自动息屏在有人时立即亮、无人达到延时后熄灭，B6 可手动开关。面板可跟随 Windows 显示状态，并在亮起时通过 HID 鼠标唤醒主机显示。
- **USB 复合设备**：当前固件枚举为 CDC + HID 鼠标（测试 VID/PID `1209:0001`），烧录复位后可能需要重新插拔 Type-C 才会重新枚举。

### C# WPF 上位机

- **数据链路**：从 LibreHardwareMonitor 的 Remote Web Server（`http://localhost:8085/data.json`）拉取并解析 JSON，先选定一块独立显卡再整块读取指标，以 1 Hz 发送性能帧。
- **面板与音频**：独占面板串口并按 `VID_1209&PID_0001&MI_00` 自动发现、重连；处理旋钮和按键回执，通过 Core Audio 切换输出设备、调整音量、静音扬声器和麦克风。
- **显示与自动化**：处理 `#S` 与 `!X`/`!W` 显示状态通知，按需用 `SC_MONITORPOWER` 控制显示器并保持有人时不自动熄屏；按 Steam/Epic/自定义库检测游戏，联动停止自动息屏、自动键盘写入和 HID 唤醒。
- **桌面集成**：提供状态、游戏、设置、日志页面，托盘常驻、单实例、关闭到托盘和登录自启；可自动拉起 Python 键盘服务。

### 键盘联动（可选）

- Python 服务支持 MCHOSE K87S 的主灯、侧灯、23 种主灯效、颜色、亮度、速度、方向、开关预设、部分键盘行为设置以及会话快照/恢复。
- `K87SPanel` 在屏幕熄灭/恢复时写入固定键盘预设，默认冷却 5 秒；锁屏不触发，游戏模式或暂停时跳过自动写入。键盘协议不重写到 C#，全部通过本地 HTTP 服务完成。

<details>
<summary>已知边界与实现范围</summary>

- 人在感应当前直接使用消抖后的 `OUT` 电平；尚无完整的 `unknown`/失联状态机，传感器断线时按无人处理。
- 目前没有由人在状态直接驱动键盘灯光的自动策略；键盘联动由显示状态和 `#S` 触发。
- 显示器唤醒依赖主机、USB 和显卡策略；锁屏、睡眠和休眠联动不在范围内。
- K87S 键盘行为设置以 `capabilities` 和 `docs/k87s-control-service.md` 为准，部分字段仅保证协议写入/读回。

</details>

## 硬件与制造资料

`PCB/` 与 `外壳/` 采用 CERN-OHL-W-2.0，可直接用于打样和复刻。

- `PCB/`：嘉立创 EDA 工程 [`桌面控制器.epro2`](PCB/桌面控制器.epro2)，以及 `按钮BUCK旋钮`、`TM1680模块` 两套模块的原理图/PCB PDF、Gerber、BOM、CPL（例如 [`按钮BUCK旋钮原理图.pdf`](PCB/按钮BUCK旋钮原理图.pdf)、[`TM1680模块原理图.pdf`](PCB/TM1680模块原理图.pdf)）。
- `按钮BUCK旋钮` 子板是一板多用（三选二）：同一块 PCB 同时预留按钮、EC11 旋钮和 Buck 降压三种电路，实际装配时按需选择焊接其中两项。
- 光敏电阻没有独立 PCB 封装：实际硬件在作为“按钮板”使用的子板上，利用未焊接的旋钮预留焊盘手工焊接分压电阻和光敏电阻，再接到 STM32 的 PA0（ADC1_IN0）。
- `外壳/`：背板、分体式前面板上半/下半和一体式前面板的 STEP/STL 模型，见 [`外壳/`](外壳/)。

主要器件：STM32F103C8T6、2 × TM1680、3 × EC11K1524406、3 × 独立按键、TLV62568（5 V→3.3 V）、光敏电阻与 HLK-LD2410D。

### 核心引脚映射（Pinout）

下表依据 [`Program/测试.ioc`](Program/测试.ioc)、[`Core/Inc/main.h`](Program/Core/Inc/main.h) 与最终固件初始化配置整理：

| 功能模块 | STM32F103 引脚 | 接线 / 说明 |
|---|---|---|
| TM1680 数码管 I²C | PA4（SCL）、PA5（SDA） | 软件 I²C，4.7 kΩ 上拉；两块 TM1680 级联，每块 3 行 × 4 位 |
| EC11 E1 | PB4（A）、PB5（B） | TIM3 编码器，A/B 内部上拉；控制面板亮度 |
| EC11 E2 | PA15（A）、PB3（B） | TIM2 编码器，A/B 内部上拉；控制主音量 |
| EC11 E3 | PA8（A）、PA9（B） | TIM1 编码器，A/B 内部上拉；控制音频输出设备 |
| 编码器按键 B1–B3 | PB7（B1）、PB6（B2）、PA10（B3） | 低电平有效；扬声器静音、亮度 AUTO/MANUAL、麦克风闭麦 |
| 独立按键 B4–B6 | PB12（B4）、PB13（B5）、PB14（B6） | 低电平有效；显示类型切换、自动息屏、手动息屏；B4–B6 另有内部上拉兜底 |
| 光敏电阻 | PA0 / ADC1_IN0 | 利用按钮子板的旋钮预留焊盘手工焊接分压电阻与光敏电阻；12 位 ADC，Vref 3.3 V |
| LD2410D 人在感应 | PB1（`LD2410_OUT`） | GPIO 输入，最终固件补内部下拉；高电平 = 有人；VCC 接 5 V、GND 共地，UART 不接入 |
| USB | PA11（DM）、PA12（DP） | Type-C USB FS；当前复合固件为 CDC + HID 鼠标，测试 VID/PID `1209:0001` |
| SWD 调试 | PA13（SWDIO）、PA14（SWCLK） | ST-Link 烧录/调试；PA15、PB3、PB4 在 JTAG 重映射后用作 EC11，SWD 保持可用 |

注：`.ioc` 的 USB_DEVICE 基类为 CDC；当前固件在 `USB_DEVICE/App/usbd_composite.c` 中组合 CDC + HID 鼠标，实际枚举以固件为准。PB10/PB11 保留为 USART3 调试日志，不是 LD2410D 的 UART。

## 仓库结构

| 路径 | 内容 |
|---|---|
| `k87s.py`、`k87s_service.py`、`k87s_controller.py`、`k87s_client.py`、`k87s_process.py`、`k87s_demo.py`、`keyboard_protocol.py`、`windows_hid.py` | Python 键盘服务、CLI、Tkinter 诊断 GUI、控制器、协议实现与 Win32 HID 层 |
| `test_*.py`、`fixtures/capture-hid.tsv` | 根目录 Python 离线测试与协议回归夹具；`k87s_smoke.py` 为显式 `--execute` 的实机验收脚本 |
| [`K87SPanel/`](K87SPanel/) | C# WPF 面板应用、Core 库、xUnit 测试以及构建/测试/发布脚本 |
| [`Program/`](Program/) | STM32F103C8T6 最终面板固件与 CubeIDE 工程 |
| [`Program/tests/`](Program/tests/) | USB 复合类与 HID 唤醒类的主机 C 测试及运行说明 |
| [`Program/README.md`](Program/README.md) | 最终固件现行规格（架构、显示、协议、构建与限制） |
| [`PCB/`](PCB/) | 电路板工程、原理图/PCB PDF、Gerber、BOM、CPL |
| [`外壳/`](外壳/) | 前面板与背板的 STEP/STL 模型 |
| [`docs/`](docs/) | 键盘控制服务/API、C# 面板与后续软硬协同约束；见 [`panel-gui.md`](docs/panel-gui.md)、[`k87s-control-service.md`](docs/k87s-control-service.md) |
| [`tools/web_oracle/`](tools/web_oracle/) | 网页驱动协议来源说明；原始 bundle 未随仓库分发 |
| `LICENSE`、`LICENSES/`、`THIRD_PARTY_NOTICES.md` | 分区许可与第三方组件声明 |

## 快速开始

复刻需要 Windows、Python 3、.NET 8 SDK、STM32CubeIDE、STM32CubeProgrammer/ST-Link，以及开启 Remote Web Server 的 LibreHardwareMonitor。

### 1. 固件构建与烧录（`Program/`）

在 STM32CubeIDE 中打开 [`Program/`](Program/)，选择 `Debug`（`-Og`）或 `Release`（`-Os`）构建，产物为 `Program/Debug/测试.elf`（Release 对应 `Release/测试.elf`）。新增功能前请核对 Flash 余量，并按 [`Program/tests/README.md`](Program/tests/README.md) 运行主机 C 测试。

用 STM32CubeProgrammer 和 ST-Link 烧录并校验：

```powershell
STM32_Programmer_CLI -c port=SWD mode=UR `
  -w "Program\Debug\测试.elf" -v -rst
```

烧录后板子的 D+ 上拉硬连，CDC 可能不会自动重新枚举，通常需要拔插一次 Type-C。当前复合设备没有固定 COM 号；`K87SPanel` 会按 `VID_1209&PID_0001&MI_00` 自动查找，也可在设置页手动指定。若 SWD 校验失败，先检查连线并尝试降低 SWD 频率。

### 2. 运行 C# 上位机（`K87SPanel/`）

先在 LibreHardwareMonitor 中开启 **Remote Web Server（默认端口 8085）**，并确认 `http://localhost:8085/data.json` 可访问，再构建、测试并运行：

```bash
cd K87SPanel
./build.sh                 # 或 dotnet build K87SPanel.sln -c Debug
./test.sh                  # xUnit v3 / Microsoft Testing Platform
dotnet run --project src/K87SPanel
```

仓库自带脚本是 Bash 脚本，Windows 下可在 Git Bash 中执行。`dotnet src/K87SPanel/bin/Debug/net8.0-windows/K87SPanel.dll --selftest` 可执行只读自检；`./publish.sh` 可生成自包含发布目录。

面板串口由 `K87SPanel` 独占，不要同时运行其他会打开该串口的工具。应用会自动重连串口并管理面板↔键盘联动；详细协议、配置和限制见 [`docs/panel-gui.md`](docs/panel-gui.md)。

### 3. 可选：独立运行/调试 K87S 键盘控制服务（`k87s.py`）

不启动 `K87SPanel` 时，可单独运行服务并用 CLI 或 Tkinter 诊断 GUI 验收：

```powershell
Set-Location <repo-root>
python .\k87s.py serve
python .\k87s.py doctor
python .\k87s.py snapshot
python .\k87s.py switch off
python .\k87s.py switch on
python .\k87s.py restore
python .\k87s_demo.py
python .\k87s.py stop
```

`K87SPanel` 运行时会在服务未启动时用 `pythonw k87s.py serve` 拉起它；服务用命名互斥量保证单实例。完整 API、令牌路径、错误码和登录自启见 [`docs/k87s-control-service.md`](docs/k87s-control-service.md)。

## 键盘联动与安全规则

K87S 联动是可选外设能力。服务已验证主/侧灯颜色、亮度、23 种主灯效、侧灯模式、速度/方向、两区灯光开关和 on/off 预设，并提供 `dry_run`、快照/恢复与只读 `capabilities`。

- **设备和通道**：只使用已验证的 MCHOSE K87S（`3837:200E`）的 `MI_01`（UsagePage=1、Usage=0、65 字节报告）；路径运行时枚举，地址白名单只有 `(0, 8)`。
- **地址 8 伴随报文**：写地址 0 的 56 字节主配置后，必须紧跟地址 8 伴随报文，负载为主配置 `[8:56]` + `[48:56]`。只写地址 0 会让键盘进入 Mac 模式并锁 Windows 键。
- **写入与限速**：每次基于实时配置，只改目标字段；先两次读取预检、保存会话快照、单写入者串行发送，并在写入后立即和保持后读回。同一动作至少间隔 300 ms，每分钟最多 20 次。
- **支持范围**：不做按键注入、Fn/Windows 键模拟、逐键颜色、宏、高级键、GIF、固件升级或 F2 保存，也不安装 Windows 服务；检测到 MCHOSE HUB 干扰时停止并报告，不结束厂商进程。

<details>
<summary>写入安全补充（摘要）</summary>

- 配置校验为 `50 xx aa bb` 前缀加固定尾部，未观察到的头直接拒绝。
- `mac_mode` 默认返回 `409 risky_setting`，需要显式 `--allow-risky`；未验证的侧灯 effect/speed 组合默认返回 `409 unsafe_side_mode`。
- 无线/磁轴专属设置在 USB 模式下拒绝；06 的持久化语义未确认，避免高频循环写入。
- `restore` 的会话快照从服务启动后第一次写入前开始；测试期间避免并发控制，写入前先 `snapshot`。
- 厂商 HUB 在任何时候都可能发包，检测到干扰应停止并报告；登录自启只写当前用户 `HKCU\...\Run`。

</details>

完整能力表、HTTP 端点、错误码和剩余边界见 [`docs/k87s-control-service.md`](docs/k87s-control-service.md)。

## 测试与验证

- **Python 离线回归（106 项，不需要硬件）**：`python -m unittest discover -v`。协议夹具为 [`fixtures/capture-hid.tsv`](fixtures/capture-hid.tsv)，当前测试使用其中 10 帧。
- **K87SPanel xUnit（113 项）**：在 `K87SPanel/` 目录运行 `./test.sh`，覆盖协议解析、LHM 数据处理、音频/显示策略、游戏检测、键盘联动、串口重连和日志缓冲。
- **固件主机 C 测试**：按 [`Program/tests/README.md`](Program/tests/README.md) 编译运行 `tests/test_usbd_composite.c` 和 `tests/test_hid_wake.c`；需要 C11 主机编译器，不参与 CubeIDE 构建。
- **实机验收**：`k87s_smoke.py --execute` 会实际写键盘，必须先保存快照、确认设备在场并完成恢复；面板与上位机联调前确认串口独占和 `1209:0001` 枚举。

## 许可（License）

本项目按内容类型分区许可，第三方组件仍适用各自许可：

| 范围 | 许可 | 位置 |
|---|---|---|
| 自研软件（固件、上位机、脚本、根目录 Python 服务） | MIT | [`LICENSE`](LICENSE) |
| 硬件设计（`PCB/`、`外壳/`） | CERN-OHL-W-2.0 | [`PCB/LICENSE`](PCB/LICENSE)、[`外壳/LICENSE`](外壳/LICENSE) |
| 文档（`docs/` 与项目说明文档） | CC BY-SA 4.0 | [`docs/LICENSE`](docs/LICENSE) |
| 第三方组件（ST HAL、CMSIS、STM32 USB Device Library、xUnit、System.IO.Ports 等） | 各自原许可 | [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)、`LICENSES/` |

根目录的 MIT 许可**仅覆盖本仓库的自研代码**，不重新授权或改变任何第三方库的许可。
ST 组件（STM32 HAL、CMSIS、STM32 USB Device Library）的声明见
`THIRD_PARTY_NOTICES.md` 与 `LICENSES/`。

## 非官方声明与使用风险

- 本项目是非官方第三方项目，与 **MCHOSE/迈从** 品牌方以及 **STMicroelectronics**
  官方均无关联，未获其赞助、授权或认可。项目中的产品名、商标仅用于说明兼容或关联对象，
  相关权利归各自权利人所有。
- 本仓库**不分发厂商驱动、厂商手册或工具包**。需要时请通过官方渠道获取：
  [MCHOSE 官网](https://www.mchose.com.cn/)、
  [ST 官网](https://www.st.com/)（STM32CubeIDE、ST-LINK 驱动等亦请从 ST 官方站点下载）。
- 修改键盘或面板配置可能造成设备行为异常；本项目不保证对设备无损害。键盘配置写入会写
  Flash，高频重复写入可能加速 Flash 损耗；请避免无故障排查目的的高频写入，并先保存可恢复
  快照。服务默认对写入限速（约 300 ms 间隔、每分钟 20 次）。
- `Program` 使用的 USB VID:PID `1209:0001` 是 [pid.codes](https://pid.codes/1209/0001/)
  分配的测试 PID，**仅限原型实验，不得用于量产或销售设备**。
- 本仓库内容按“现状”提供，不提供任何明示或默示担保；使用风险由使用者自行承担。
