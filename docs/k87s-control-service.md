# K87S 键盘灯光控制服务

`k87s.py` 是常驻用户态本地服务，通过 HTTP 控制 MCHOSE K87S（`3837:200E` 的 `MI_01`，UsagePage=1、Usage=0，65 字节 HID 报告）的灯光与部分键盘行为。不安装/替换/签名驱动，不需要管理员权限；仅支持该控制接口。范围：已验证的灯光 + 网页驱动派生的键盘行为字段；不做按键注入、Fn/Windows 模拟、逐键颜色、宏、高级键、GIF、固件升级、F2 保存或未识别地址写入。写入使用 56 字节主配置 + 地址 8 伴随报文。

## 1. 组成

| 文件 | 职责 |
|---|---|
| `k87s_service.py` | `127.0.0.1:47322` HTTP 服务、Bearer token、路由、JSONL 日志与单实例互斥 |
| `k87s_controller.py` | 串行读-改-写、会话快照、限速、预检、ACK/读回与有界恢复 |
| `k87s_client.py` | 零依赖客户端；解析 URL 与 token |
| `k87s.py` | CLI：`serve`/`on`/`off`/`switch`/`set`/`settings`/`capabilities`/`state`/`status`/`snapshot`/`restore`/`doctor`/`stop`/自启 |
| `keyboard_protocol.py` | 唯一协议实现：布局、codec、报文、校验、字段适用性与地址白名单 |
| `windows_hid.py` | Win32 HID 枚举/读/写/重连 |
| `k87s_demo.py`、`k87s_smoke.py`、`k87s_process.py` | Tkinter 手工验收 GUI；显式 `--execute` 实机冒烟；厂商 MCHOSE HUB 检测 |
| `test_k87s_*.py` | 控制器、服务、客户端与 GUI 的离线测试 |

## 2. 快速开始

```powershell
python .\k87s.py serve
python .\k87s.py doctor
python .\k87s.py on
python .\k87s.py set --main-brightness 40 --main-effect light-6 --main-color "#00ff00"
python .\k87s.py settings --set sleep_time=7 --dry-run
python .\k87s.py snapshot / restore / stop
```

- `on` = 两区亮度 100 + 侧灯常用模式 `(0,0)`；`off` = 两区亮度 0 + 侧灯关闭模式 `(4,1)`。`set` 只改显式给出的字段，其余字节原样保留。
- 服务默认监听 `127.0.0.1:47322`；token、`client.json`、`session-backup.json` 与 `logs\service-*.jsonl` 位于 `%LOCALAPPDATA%\K87SControl\`。客户端自动读取 token；`K87S_URL`、`K87S_TOKEN` 可覆盖连接参数。
- `serve` 支持 `--port`、`--no-auth`、`--vendor-app warn|block`。`install-autostart`/`uninstall-autostart` 写当前用户 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\K87SControl`；这是用户登录自启，不是 Windows 服务。

## 3. HTTP API

除 `--no-auth` 开发模式外，每个请求都需带 `Authorization: Bearer <token>`。成功响应为 `{"ok":true,"api":1,"result":{...}}`，失败为 `{"ok":false,"api":1,"error":{"code":"...","message":"...",...}}`。

| 方法与路径 | 作用 |
|---|---|
| `GET /v1/health` | 存活检查，不碰设备（也需 token） |
| `GET /v1/status` | 服务/设备/灯光/干扰/限速状态 |
| `GET /v1/state` | 实时配置、灯光/行为字段、`lighting_switch` |
| `GET /v1/capabilities` | 字段、只读/风险/适用性，不碰设备 |
| `POST /v1/lighting` | 改指定灯光字段；可带 `force`/`dry_run`/`allow_unverified_side` |
| `POST /v1/settings` | 改指定行为字段；可带 `force`/`dry_run`/`allow_risky` |
| `POST /v1/preset` | `{"name":"on"}` 或 `{"name":"off"}` |
| `POST /v1/snapshot` | 保存当前配置为会话快照 |
| `POST /v1/restore` | 恢复会话快照；可传 `config_hex`、`force` |
| `POST /v1/stop` | 退出服务 |

`{"lighting":false}` 等价网页“灯光效果”开关：两区亮度写 0，不改灯效/颜色/速度/侧灯模式；`true` 恢复关灯前亮度（进程内记忆；冷启动取当前亮度或 100）。必须单独发送，不能与 `main`/`side` 混用；协议无独立总开关位。`state.lighting_switch` 给出两区当前是否亮。

```python
from k87s_client import K87SClient
c = K87SClient()
c.preset('on')
c.settings({'sleep_time': 7}, dry_run=True)
```

## 4. 灯光字段

`main`（主背光）与 `side`（侧灯/指示灯）各自支持：

| 字段 | 取值 | 说明 |
|---|---|---|
| `effect` | 主：`light-0`…`light-22` 或 0…22；侧：`flowing`/`neon`/`constant`/`breathing`/`off`（0…4） | 网页驱动灯效编号 |
| `brightness` | 0…100 | 亮度 |
| `speed` | 0…4 | 网页 UI 速度；写入时按 `4 - speed` 存 |
| `direction` | 0…1 | 仅 `main` |
| `color` | `#RRGGBB` | 写 RGB 并将 `color_disabled` 置 0 |
| `color_index` | 0…255 | 写预设色索引并将 `color_disabled` 置 1；与 `color` 互斥 |

侧灯只有一个灯带，`side2` 被拒；`main.effect` 显示名称未从网页 UI 提取（`effect_name` 为 null，`effect_id` 是稳定标识）。侧灯 `effect`/`speed` 原始字节对与“指示灯模式”相同：`off=(4,1)`、`common=(0,0)`；其他组合默认返回 `409 unsafe_side_mode`，仅显式 `allow_unverified_side`（CLI `--allow-unverified-side`、HTTP 布尔字段）才写入。未验证组合可能触发 Fn 卡住或 Windows 键锁，该开关仅用于测试。逐键灯效、宏、固件命令不在范围内。

## 5. 键盘行为字段

字段来自网页驱动主 bundle 的 `xe`/`we`/`ke` codec，与灯光共用 56 字节配置；服务只按位改显式字段，其余字节原样保留。`state` 的 `performance` 只读；`POST /v1/settings` 接受 `{"字段名":值,...}` 及 `force`、`dry_run`、`allow_risky`。

| 字段 | 字节/位 | 范围 | K87S USB 适用性 |
|---|---|---|---|
| `mac_mode` | byte 1 低 4 位 | 0…15 | 风险字段；默认 `409 risky_setting`，`allow_risky` 才写，可能切 Mac 层/锁键 |
| `report_rate` | byte 4 低 4 位 | 0…15 | 适用 |
| `lock_win`/`lock_alt_tap`/`lock_alt_f4` | byte 6 bit0/1/2 | 0/1 | 适用（锁 Win / Alt-Tab / Alt-F4） |
| `debounce_level` | byte 7 高 3 位 | 0…7 | 适用 |
| `sleep_time` / `sleep_mode` | byte 35 / 36 | 0…255 | 适用；`sleep_time` 唯一做过实机写读回/恢复，`sleep_mode` 仅协议 |
| 只读：`rf_battery`、`is_charging`、`work_mode` | byte 32/32/34 | — | 不能写，尝试写返回 400 |
| 不适用字段：`tick_rate`、`dead_zone`、`tachyon_mode`、`bottom_rapid_trigger`、`travel_check`、`rtsmart`、`debug_mode`、`roller_type`、`rf_bt_ch`、`report_rate_2_4g` | — | — | USB 模式拒绝，返回 `409 unsupported_setting` |

- `mac_mode` 为 2 且未显式给 `lock_win` 时，会清除 `lock_win`（与网页 UI 一致）。
- `capabilities` 的 `verified.settings` 只列 `sleep_time`，其余设置字段在 `unverified_settings`；协议写入/读回不等于物理按键效果已验证。

## 6. 写入安全规则

1. **读实时配置再改**：每次写先读当前配置，只改目标偏移并重算校验；不拿抓包或旧快照覆盖当前状态。未识别配置头直接拒绝。
2. **主配置 + 地址 8 伴随报文**：写地址 0 后必须紧跟地址 8；缺少伴随报文会让键盘进入 Mac 模式并锁 Windows 键。
3. **预检**：写入前间隔 250 ms 读两次，不一致则判为干扰、不发写报文，返回 `409 interference`。
4. **快照**：本次会话第一次写入前把设备信息与完整配置写入 `session-backup.json`；`restore` 默认用它，也可传 `config_hex`。
5. **限速**：同一动作至少间隔 300 ms，每分钟最多 20 次；超限返回 `429 rate_limited`（带 `retry_after_s`）。
6. **验证**：写后等待 300 ms 再读回；不符返回 `500 verify_failed`。ACK 丢失时先读回，已生效就不重发；读回仍是旧值才允许一次有界重试。地址 8 失败返回 `500 companion_failed`。
7. **厂商 HUB**：`--vendor-app warn` 检测到 `MCHOSE HUB.exe` 警告并继续，`block` 直接拒绝；跨进程互斥不保证，检测到干扰应停止。
8. **06 持久化语义未确认**：限速只能降低风险；无人值守长时间运行前仍需调查。

## 7. 已知限制

- 只支持 `3837:200E` 的 `MI_01`（65 字节报告）；其他型号/地址、F2 保存、固件升级、驱动替换、内核虚拟设备与按键注入不在范围内。
- 只有 `sleep_time` 完成实机写/读回/恢复；其余设置字段仅做协议层写入，物理效果（锁 Win、休眠等）未逐项验证。`mac_mode` 与未验证侧灯组合默认被拒，显式允许是受控测试而非长期保证。
- 显示器息屏、锁屏、系统睡眠/休眠、USB 重连和重启后的持久性未验证；登录自启随用户登录启动，登录前/锁屏后行为不保证。
- 厂商 HUB 并发写入的最终一致性无法保证；检测只能降低概率。

## 8. 错误码与排查

HTTP 错误：`400 invalid_request`；`401 unauthorized`；`404 not_found`；`405 method_not_allowed`；`409 interference`/`vendor_conflict`/`device_mismatch`/`unsupported_setting`/`unsafe_side_mode`/`risky_setting`/`no_snapshot`；`429 rate_limited`；`500 write_failed`/`companion_failed`/`verify_failed`/`snapshot_failed`/`internal`；`503 device_not_found`/`device_ambiguous`/`device_io`/`device_offline`。客户端另有 `service_unavailable`、`timeout`。

| 现象 | 检查 |
|---|---|
| `service_unavailable` / `401` | 服务是否运行；令牌文件是否存在；请求是否带 Bearer token |
| `503 device_*` | 键盘是否连接且唯一；`doctor` 的 HID 行；关闭占用设备的程序 |
| `409 interference` / `vendor_conflict` | 厂商软件或另一程序在写；停止并发写入；必要时关闭 HUB |
| `409 unsafe_side_mode` / `unsupported_setting` / `risky_setting` | 侧灯组合未验证或不适用字段；改用 `on`/`off` 预设；写 `mac_mode` 需显式 `allow_risky` |
| `429 rate_limited` | 降低调用频率；响应带 `retry_after_s` |
| `500 companion_failed` / `verify_failed` | 查快照并恢复、检查 Fn/Win 键；不无限重试 |
| 端口被占用 | 用 `--port` 换端口；客户端用 `K87S_URL`/`client.json` 跟随 |

## 9. 测试

- 离线回归：`python -m unittest discover -v`（不碰设备）。
- 实机冒烟：`python .\k87s_smoke.py --execute` 会进行有界写入，先快照、逐项写入，最后在 `finally` 恢复快照。
