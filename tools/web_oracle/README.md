# 网页驱动协议来源（web_oracle）

本目录只保留协议来源与结论说明；原始网页驱动 bundle 未随公开仓库分发。

## 来源

- MCHOSE 网页驱动：`https://www.mchose.com.cn/#/keyboard?deviceName=MCHOSE+K87S`
- 静态资源清单：`https://www.mchose.com.cn/cizhou/CZ_SHARED_DATA/asset-manifest.json?v=1`

上述页面会随厂商更新而变化。需要核对协议时，请自行通过官方页面获取当前资源并注意
厂商的使用条款；不要在本仓库分发厂商的网页驱动文件。

`keyboard_protocol.py` 的布局和 codec 是从这些客户端逻辑整理得到的，不是猜测；当前实现
以 `keyboard_protocol.py` 为唯一事实源，回归测试使用根目录 `fixtures/capture-hid.tsv`。

## 关键结论（已移植到 `keyboard_protocol.py`）

- 报文：`0x55` 包头 + 命令 + 校验 + `size/offset` + 数据；56 字节主配置走地址 0。
- 主灯：`effect` 8、`brightness` 9、`speed` 10（网页 UI 的 0..4 与存储的 4..0 相反）、
  `direction` 11、`color_disabled` 12、`color_index` 13、RGB 14..16。
- 侧灯：`effect` 24、`brightness` 25、`speed` 26、`color_disabled` 27、`color_index` 28、
  RGB 29..31；侧灯只有一条灯带，没有 side2。
- 性能/键盘设置：`we`/`xe` codec；字段与 USB 适用性见 `k87s.py capabilities`。
- 当前 `_validate_config` 接受 `50 xx aa bb` + 固定尾部 `10101010`，不再使用旧
  `CONFIG_MAGICS` 列表。

## 注意

- 这里总结的是网页驱动的**客户端**逻辑；固件仍可能拒绝某些组合。写入前用只读
  `read_config` 对照实时配置，未知字段不猜测。
- 地址 8 伴随报文规则来自历史抓包分析，不在网页客户端逻辑里；不要因为网页资料里没有就删掉它。
- 本仓库不包含网页驱动 bundle；运行时也不依赖这些资源。
