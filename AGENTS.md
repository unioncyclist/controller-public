# K87S 开发与贡献约定

本文件是当前仓库的开发约定，不是历史记录。当前行为以 `README.md`、`docs/` 和实际代码为准；
不要按早期阶段记录推断当前功能。

## 项目范围

- Python 用户态键盘控制服务：`k87s.py` + `k87s_service.py` + `k87s_controller.py` +
  `keyboard_protocol.py` + `windows_hid.py`，附 CLI、Tkinter 诊断 GUI 和离线测试。
- `K87SPanel/`：C# WPF 常驻面板上位机，负责面板串口、LibreHardwareMonitor、Core Audio、
  Display/DPMS、游戏检测、托盘/自启与屏幕↔键盘联动。
- `Program/`：STM32F103C8T6 最终面板固件（TM1680 数码管、旋钮/按钮、性能显示、
  LD2410D 人在 GPIO、USB CDC+HID 复合设备）。
- 不是内核驱动，不替换厂商 HUB，也不通过输入模拟或钩子控制键盘。

当前没有实现完整的通信适配器、人在状态机和自动灯光策略；后续约束见
`docs/panel-gui.md` §13。不要将拟议功能写成已经验证。

## 常用命令

在仓库根目录执行：

```powershell
python -m unittest discover -v      # 106 项离线测试；不需要硬件
python .\k87s.py serve               # 本地键盘控制服务
python .\k87s.py doctor              # 状态/设备诊断
python .\k87s_demo.py                # Tkinter 诊断 GUI
```

C# 面板：

```powershell
cd K87SPanel
./build.sh
./test.sh
./publish.sh
dotnet src/K87SPanel/bin/Debug/net8.0-windows/K87SPanel.dll --selftest
```

固件：用 STM32CubeIDE 构建 `Program`（Debug/Release 均可）；首次构建前确认工具链版本并
查看 `tests/README.md` 运行两个 host C 测试。新增固件功能前先核对 `.cproject` 的 Flash 余量。

## 代码地图

| 路径 | 职责 |
|---|---|
| `k87s_service.py` | `127.0.0.1:47322` HTTP 服务、Bearer token、单实例互斥、JSONL 日志 |
| `k87s_controller.py` | 单写入者、实时读-改-写、快照、限速、预检、ACK/读回、地址 8 伴随报文 |
| `k87s_client.py` | 零依赖客户端 |
| `k87s.py` | CLI：`serve`/`on`/`off`/`switch`/`set`/`settings`/`capabilities`/`state`/`snapshot`/`restore`/`doctor` 等 |
| `k87s_demo.py` | 独立 Tkinter GUI，全部走服务 API |
| `k87s_smoke.py` | 带快照/恢复的实机验收；必须显式 `--execute` |
| `k87s_process.py` | 检测厂商 MCHOSE HUB 进程 |
| `keyboard_protocol.py` | 唯一协议实现：布局、codec、报文、校验、地址白名单 |
| `windows_hid.py` | Win32 HID 枚举/读/写/重连 |
| `fixtures/capture-hid.tsv` | 协议回归夹具（当前测试只使用其中 10 帧） |
| `K87SPanel/` | C# 面板应用与 xUnit 测试；结构见 `docs/panel-gui.md` |
| `Program/Core/`、`USB_DEVICE/` | 最终固件源码、USB 复合类与 HID 唤醒 |
| `Program/tests/` | 固件 host C 测试；命令见该目录 `README.md` |
| `Program/README.md` | 最终固件现行规格（架构、显示、协议、构建与限制） |
| `tools/web_oracle/README.md` | 网页驱动协议来源说明；原始 bundle 未分发 |
| `PCB/`、`外壳/` | 电路板与外壳制造资料，CERN-OHL-W-2.0 |
| `docs/` | 键盘服务/API、C# 面板与后续软硬协同约束 |

## 键盘协议与写入安全（必须保持）

- 只使用已验证设备 `3837:200E` 的 `MI_01`（UsagePage=1、Usage=0，65 字节报告）；
  HID 路径必须在运行时枚举，不硬编码。
- 写地址 0 的 56 字节主配置后，**必须紧跟地址 8 伴随报文**：负载 = 主配置 `[8:56]` +
  `[48:56]`。只写地址 0 会让键盘进入 Mac 模式并锁 Windows 键。
- 地址白名单为 `(0, 8)`；其他地址、F2 保存、升级、驱动替换或 USB 断电需要单独调查与授权。
- 每次写入只改目标字段，未知字段原样保留；配置校验是 `50 xx aa bb` 前缀 + 固定尾部，
  未观察到的头部直接拒绝。
- 写入流程：预检两次读 → 快照 → 单写入者串行 → ACK → 立即读回 + 保持后读回 → 有界故障
  处理。失败时报告并恢复，不无限重试。
- `mac_mode` 默认 `409 risky_setting`，需要显式 `--allow-risky`；侧灯未验证的 effect/speed
  组合返回 `409 unsafe_side_mode`，需要显式 `--allow-unverified-side` /
  `allow_unverified_side`。无线/磁轴专属设置在 USB 模式被拒绝。
- `restore` 的会话快照只覆盖服务启动后的第一次写入前；服务重启后基线会更新。完整快照恢复
  可能覆盖其他控制器在测试期间的改动，测试期间避免并发操作。
- 厂商 MCHOSE HUB 在任何时候都可能发包：检测到干扰就停止并报告，不要争抢或结束厂商进程。
- 06 的持久化语义未确认：避免高频循环写入；写入限速（约 300 ms 间隔、每分钟 20 次）不得绕过。
- 不模拟 Fn/Windows 键、不写逐键颜色/宏/高级键/GIF/固件升级/F2 保存；不安装 Windows 服务。

## 面板与固件约束

- 面板串口被 `K87SPanel` 独占；不要同时运行其他会打开面板 COM 口的工具。
- 协议语义以 `docs/panel-gui.md` §5 与 `Program/README.md` 为准：`!G` 游戏模式、`#H`
  人在状态（含 `cause`）、`!X` 显示器电源状态、`!T` 无人延时、`#S` 键盘联动。
- 不要同时运行多个上位机或其他会打开面板串口的工具；固件 `#S`/`!W`/`!X` 的不回环约束必须保持。
- LD2410D 接线以最终方案为准：`OUT → PB1`（固件在初始化时补内部下拉），`GND` 共地，
  `VCC` 接 5 V（贴 LDO 版本）；PB10/PB11 不接 UART。高电平 = 有人，低电平 = 无人；
  `unknown`/失联不得当作无人。
- 面板 3V3 来自 USB 5V 降压；5/16 以上亮度的供电纹波/掉压未完整实测，调高亮度前先确认
  供电路径。
- 改动 `Program` 时优先只改 `USER CODE` 区；不要随意改 `.ioc` 外设配置。Flash 余量紧张，
  新增功能前核对构建尺寸。
- 做编码器/按钮输入、显示/旋钮/性能显示/息屏/A0/人在传感器见 `Program/README.md`。

## 测试与验收流程

1. 先区分纯软件、硬件/固件还是联调；写明改动边界和验收场景，不把建议写成既成事实。
2. 纯逻辑改动先加离线测试；完成条件是现有 106 项 Python 测试和新增测试全部通过。
3. 硬件测试前先确认本次请求的授权范围，再枚举并**唯一定位**目标、读取实时配置；
   目标不唯一或数据异常时不写入。
4. 写入前保存可恢复快照；只基于实时配置改目标字段；串行发送并验证 ACK、立即读回和
   保持后读回。失败时给出明确报告和恢复路径。
5. 临时测试后恢复完整快照并再次验证；失败则保留备份并说明。
6. 报告测试命令与结果，把协议读回、肉眼效果、息屏/睡眠验证分别列出。文档任务只做离线检查，
   不要为“验证文档”重复写入设备。
7. 修改文档后检查本地链接和已移除文件的引用；不要留下指向不存在路径的说明。
8. 提交前确认 `git status` 不包含运行日志、构建产物、`__pycache__/`、`.tmp/` 等被忽略内容；
   不要用 `git add -f` 绕过 `.gitignore`。未经用户要求不要提交或推送。

## 按任务读取

- 使用服务、CLI、GUI、API：`README.md` → `docs/k87s-control-service.md`；
  参数以 `python k87s.py --help` 为准。
- 做 C# 面板、屏幕↔键盘联动、游戏检测、音频短名、托盘/自启、`!G`/`#H` 联调：
  `docs/panel-gui.md`；协议扩展见 §5，已知限制见 §10/§11，后续自动策略约束见 §13。
- 改协议布局/codec：`keyboard_protocol.py`；网页协议来源见 `tools/web_oracle/README.md`。
- 改控制器/写入流程：`k87s_controller.py`；保持预检、快照、伴随报文、读回、限速不变量。
- 改 STM32 固件/面板协议：`Program/README.md`；host 测试见
  `Program/tests/README.md`。
- 做后续传感器适配器、人在状态机或自动灯光：先读 `docs/panel-gui.md` §13；未到位时只用模拟
  事件测状态机，不把模拟结果写成实机结论。

## 公开仓库内容边界

- 硬件资料：`PCB/`（嘉立创 EDA 导出）与 `外壳/`（STEP/STL），采用 CERN-OHL-W-2.0。
- 文档：`docs/` 采用 CC BY-SA 4.0；自研软件采用 MIT；第三方声明见 `THIRD_PARTY_NOTICES.md`
  与 `LICENSES/`。
- 不随仓库分发：旧 Git 历史、厂商手册/工具包、USB 原始抓包与实验日志、网页驱动原始 bundle、
  运行日志、构建产物、个人备份。回归测试只使用 `fixtures/capture-hid.tsv`。
