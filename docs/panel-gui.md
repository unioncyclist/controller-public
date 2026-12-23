# K87S Panel：C# 面板应用

K87SPanel 是常驻 C# WPF 应用，负责面板串口、LibreHardwareMonitor、Core Audio、显示/DPMS、游戏检测、托盘/自启与屏幕↔键盘联动。面板串口由 K87SPanel 独占；不要同时打开该串口的其他工具。固件协议与限制见 [`Program/README.md`](../Program/README.md)。

## 1. 目标与边界

- 单窗口 WPF + 托盘；状态/游戏/设置/日志四页；关闭隐藏到托盘，单实例唤起。
- 负责：面板串口（`VID_1209&PID_0001&MI_00`）、LHM 1 Hz `$` 帧、Core Audio、DPMS/显示通知、游戏检测、开机自启。
- 键盘 HID 仍由 Python 服务实现；C# 通过 `k87s.py serve`（`127.0.0.1:47322`）调用，服务未运行时用 `pythonw` 拉起。
- 不做：C# 重写键盘协议、保证软件点亮已熄灭的物理屏、锁屏联动、传感器故障检测、06 持久化、外置 HID、输入模拟/钩子。

## 2. 架构

单进程：面板串口 + LHM + Core Audio + 隐藏消息窗口（DPMS/显示通知）+ 游戏检测；键盘走 HTTP → `k87s.py serve`。串口、音频、DPMS、状态机同进程，无 IPC；串口自动重连。

## 3. 文件地图

核心库 `K87SPanel/src/K87SPanel.Core/`：`Config.cs` 配置/状态；`PanelProtocol.cs` 报文；`PanelLink.cs` 串口/重连；`Lhm.cs` LHM；`Audio.cs` Core Audio；`Display.cs` DPMS、`!X`/`!W`；`KeepAwake.cs` 保持亮屏；`KeyboardClient.cs` 服务；`Games.cs` 游戏检测；`Policy.cs` 联动/仲裁；`ShortNames.cs` 短名；`Logging.cs`/`LogBuffer.cs`/`LogRetention.cs` 日志。

界面与工程：`K87SPanel/src/K87SPanel/` 四页、托盘、自启、单实例、`--selftest`；`K87SPanel/tests/K87SPanel.Core.Tests/` xUnit v3/MTP 测试；`build.sh`/`test.sh`/`publish.sh`。

## 4. 功能落点

| 功能 | 实现 |
|---|---|
| 无人延时 | 设置 1–600 s → `!T,<ms>`；滑块 500 ms 防抖 |
| 游戏抑制 | 四态检测 → `!G,1`；固件暂停自动息屏/`#S`/HID；PC 跳过键盘写入/保持亮屏 |
| 键盘随屏 | `#S`/显示通知 → 关灯/预设；Windows 自动熄屏也触发；面板走 `!X` |
| 音频短名 | endpoint GUID 覆盖 `config.shortNames`；缺省内置表/派生 |
| 连接状态 | 状态页 5 行 + 托盘 tooltip + 底部状态条 |
| LHM 状态 | 1 Hz 拉取；在线显示数据年龄，离线显示原因；断流面板 `----` |
| 托盘/自启 | `NotifyIcon`；关闭隐藏；HKCU Run `--autostart`；单实例 |

## 5. 固件协议扩展

| 方向 | 报文 | PC 侧语义 |
|---|---|---|
| PC→MCU | `!T,<ms>` | 自动息屏延时 1000..600000 ms；连接后/设置变化时下发 |
| PC→MCU | `!G,<0\|1>` | 1=游戏模式（固件暂停自动息屏/自动 `#S`、面板恒亮、抑制 HID）；0=退出重评 |
| PC→MCU | `!X,<0\|1>` | 0=显示器熄灭，1=亮；幂等、不进快照；仅在 `StateKnown` 后下推；面板串口重连补发 |
| PC→MCU | `!W,<0\|1>` | PC 曾因 `#S,0` 请求关屏而显示器又亮时发 1，让固件退息屏且不回发 `#S,1` |
| MCU→PC | `#H,<present>,<off>,<auto>[,<cause>]` | 人在/程序息屏/B5 开关/原因（0 亮、1 手动、2 自动无人、3 PC 熄屏）；兼容 3 字段；`present` 供保持亮屏/状态页 |

`#S,0` 由 PC 执行 DPMS，关屏前释放保持亮屏；游戏模式收到的 `#S` 视为手动。完整 `$`/`#`/`!` 协议见固件文档。

## 6. 配置、数据与日志

- `config.json`（`%LOCALAPPDATA%\K87SPanel\`）：无人延时 1–600 s、键盘联动/预设/冷却 0–30 s/连接预设、短名/游戏/游戏抑制/自启/串口/服务路径/暂停/保持亮屏；原子写，损坏回退默认。
- `state.json`：`keyboardOffPending`（上次由本程序关灯未恢复）、`keyboardOffAt`、`lastExit`；启动时屏幕已亮且 pending 则恢复键盘。
- LHM：1 Hz 拉取 `data.json`，8 项进 `$`；缺任一必需传感器不发帧并报错。先选一块 GPU 节点再取全部指标：按型号区分独显（NVIDIA/GeForce、Radeon RX/PRO/VII、带型号 Arc）与核显；独显读不出温度/占用退回下一块，不跨卡拼数据。
- 显存：专用 GPU 内存占用率，优先 `D3D Dedicated Memory Used ÷ Total`，退回 `GPU Memory Used ÷ Total`；不用 `Load/GPU Memory` 活动率；都缺按缺传感器报错（面板 `----`）。
- 日志：内存 800 条 + 按天 `panel-yyyyMMdd.jsonl`，留 7 天，>5 MB 轮转 `.1`；按写入序号刷新（`MM-dd`），清空仅隐藏；仅记录 `[UI]`，忽略 `[A0]`/`[PRES]`/`[PANEL]`。
- 串口：自动发现 `VID_1209&PID_0001&MI_00` 并过滤幽灵端口；115200 8N1、DTR/RTS 高、读超时 200 ms；失败 2 s 重试；连续 3 次写失败/已连后 6 s 无字节/打开后 15 s 无首字节重开。

## 7. 键盘联动语义

- 熄灭/恢复：`POST /v1/lighting {"lighting":false}`（两区亮度 0，灯效/颜色保留）并读回；恢复写回设置页固定预设（`main`/`side` patch，留空不指定）。
- 冷却：关屏请求后默认等 5 s 再写“键盘熄灭”（0–30 s，0=立即）；屏幕在冷却期内回来则取消。
- 连接：键盘上线先写 `off`、等 0.5 s 再写常用预设；游戏/暂停跳过，间隔 ≥5 s；屏幕已亮且待恢复只补常用预设。
- 触发：`#S`、显示通知、睡眠/唤醒；锁屏不触发；游戏/暂停跳过自动键盘写入与保持亮屏，手动 B6 的显示动作仍执行；失败每 1.5 s 重试 3 次后报错，409 只报告。
- 面板跟随：显示通知先发 `!X` 再走键盘链路；仅收到真实通知后下推；串口重连补发；启动状态未知不补发。
- 待恢复：`keyboardOffPending` 防“关屏时退出→重启后键盘一直黑”；屏幕亮且键盘在线每 15 s 重试；重连后自动补写。
- 保持亮屏：专用线程持 `ES_CONTINUOUS|ES_DISPLAY_REQUIRED`，不注入/不钩子/不轮询输入；开关关/暂停/游戏/显示已知灭时释放；`#H` 超 15 s 视未知释放；有人持有，刚无人 10 s 内保持；仅保显示、不保系统睡眠。

## 8. 游戏检测

- Steam：注册表 `SteamPath` + `libraryfolders.vdf` 的 `path`，读 `appmanifest_*.acf` 的 `name`/`installdir`。
- Epic：`%PROGRAMDATA%\Epic\EpicGamesLauncher\Data\Manifests\*.item`；自定义库根目录含 `steamapps` 按 Steam 库扫描。
- 匹配分：exe 完整路径 4 > 安装目录前缀 3 > 进程名 2，只匹配启用项。四态：空闲 → 等待启用（默认 3 s） → 游戏中 → 等待停用（默认 10 s），方向变化即取消；延迟可调；进程 2 s 采样，PID→路径缓存。

## 9. 构建、运行与测试

```powershell
cd K87SPanel
./build.sh
./test.sh                  # xUnit v3 MTP
./publish.sh               # 可选：自包含 win-x64
dotnet run --project src/K87SPanel
dotnet src/K87SPanel/bin/Debug/net8.0-windows/K87SPanel.dll --selftest
```

- `--selftest` 只读：串口、服务健康、LHM、Steam/Epic、音频、显示窗口；报告写 `%LOCALAPPDATA%\K87SPanel\selftest.txt`。
- 服务未运行时用 `pythonw k87s.py serve` 拉起；脚本从应用目录向上最多 8 层搜索，也可在设置页指定。

## 10. 验证边界

以下仍未完整验证：

- HID 唤醒抑制的实机计数、游戏模式下面板恒亮的目视；黑屏时 B6 清 `!X` 及游戏模式下的 `!X`（代码已实现，未目视）。
- 物理键盘背光是否真随屏幕熄灭（主机/键盘省电会混淆）；`sleep_time` 单位未标定；保持亮屏长跑与 `powercfg /requests` 计数。
- GPU 整块取值/专用显存解析已覆盖，面板端目视与长跑未完整覆盖。

## 11. 已知限制与故障排查

- 独占面板串口，运行期间不能再开 sscom 等工具。
- 部分 Modern Standby 主机会挂起 USB：键盘可能掉出 USB，软件无法给不存在的设备写灯，需按键盘或拔插重新枚举。
- 烧录/复位后 CDC 不自动重枚举，需拔插一次 Type-C；应用每 2 s 重试，正常拔插/掉线自动恢复。
- DPMS 开屏可靠性取决于主机与显示栈：部分笔记本上 `SC_MONITORPOWER -1` 只改系统显示状态，物理屏可能需真实输入才亮；应用不把显示通知=1 当作物理屏亮。
- 游戏模式的 HID 抑制只挡新请求和未发出的报告；已提交 USB 的报文无法撤回。
- 服务 401：`/v1/health` 也要求 Bearer token；厂商 HUB 只报告、不结束进程/不争抢；仅 `[UI]` 进日志，`[A0]`/`[PRES]`/`[PANEL]` 忽略。

## 12. 未实现

- 日志页只读内存缓冲（≤800 条），重启后历史浏览未实现。
- 完整无人值守自动灯光策略未实现；边界见 §13。

## 13. 软硬件协同与自动策略约束

后续接入传感器、通信适配器、人在状态机或自动灯光时必须保持：

- 链路：`传感器/MCU → 适配器 → 人在状态机 → 灯光策略 → 键盘配置控制器 → HID`；传感器只上报事件，适配器管连接/解析/心跳，状态机管去抖/延时/unknown，策略产出目标；键盘写入复用 `k87s_controller.py`。
- 约束：`unknown` 不等于 `absent`，失联不得当无人；解析限制大小并拒绝非法输入；帧格式/版本/握手/心跳/超时/部署待约定；去重、顺序、重启识别、手动覆盖、启动接管、重连先定义；超时用 PC 单调时钟；熄屏、锁屏、睡眠/休眠是不同场景。
- 策略：用户偏好与当前输出分离；重复状态防抖，心跳不写配置；`unknown`/失联保持最近确认输出并报故障；目标不存在/不唯一不向其他 HID 发送；重连重新枚举核验读配置；超时/校验先读回再有界恢复；厂商竞争只报告；崩溃/掉电留快照；06 未确认不做高频写。
- 顺序：离线状态机 → 独立键盘控制器（已实现） → 传感器固件（OUT→PB1 已有）与适配器/状态机/自动策略（未实现） → 有监督联调（有人/离开/抖动/失联/重连/手动） → 电源/锁屏/睡眠/拔插/自启与长期稳定性。
