# 第三方组件与许可声明

本仓库包含下列第三方组件。它们适用各自的许可条款，**不受**本仓库根目录 MIT、
`PCB/` 与 `外壳/` 的 CERN-OHL-W-2.0，或 `docs/` 的 CC BY-SA 4.0 重新授权。
第三方许可全文放在 [`LICENSES/`](LICENSES/)。

## 固件（`Program/`）

| 组件 | 仓库内位置 | 许可 | 版权 / 来源 | 许可文本 |
|---|---|---|---|---|
| STM32F1xx HAL Driver | `Program/Drivers/STM32F1xx_HAL_Driver/` | BSD-3-Clause | STMicroelectronics | [`LICENSES/BSD-3-Clause.txt`](LICENSES/BSD-3-Clause.txt) |
| CMSIS Core 与 STM32F1 设备头文件 | `Program/Drivers/CMSIS/` | Apache-2.0 | ARM Limited；STMicroelectronics（设备头文件） | [`LICENSES/Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| STM32 USB Device Library | `Program/Middlewares/ST/STM32_USB_Device_Library/` | ST SLA0044 Rev5（2018-02），Ultimate Liberty license | STMicroelectronics | [`LICENSES/ST-SLA0044.txt`](LICENSES/ST-SLA0044.txt) |

说明：

- STM32 USB Device Library 的每个源文件头部带有 SLA0044 声明，许可文本来源为
  <https://www.st.com/resource/en/license_agreement/SLA0044.txt>。
- STM32 HAL 的 `LICENSE.txt` 指明在未随包附带其他许可文件时适用 BSD-3-Clause；
  CMSIS Core 的 `LICENSE.txt` 为 Apache-2.0；`Drivers/CMSIS/Device/ST/STM32F1xx/LICENSE.txt`
  指明设备头文件适用 Apache-2.0。
- `Program/` 下的 `.ioc`、启动文件、链接脚本等工程脚手架由 STM32CubeMX/STM32CubeIDE
  生成，其再分发条款以随附的 ST 许可与 `LICENSES/` 中的文本为准。

## 上位机与测试（`K87SPanel/`）

| 组件 | 版本 | 用途 | 许可 | 许可文本 |
|---|---|---|---|---|
| `System.IO.Ports` | 8.0.0 | `K87SPanel.Core` 串口访问 | MIT（.NET Foundation and Contributors） | [`LICENSES/System.IO.Ports-MIT.txt`](LICENSES/System.IO.Ports-MIT.txt) |
| `xunit.v3.mtp-v2` | 4.0.3 | `K87SPanel.Core.Tests` 测试框架 | Apache-2.0（xUnit.net 另有零星 MIT 例外，见声明） | [`LICENSES/Apache-2.0.txt`](LICENSES/Apache-2.0.txt)、[`LICENSES/xunit-LICENSE.txt`](LICENSES/xunit-LICENSE.txt) |

通过 NuGet 还原的传递依赖同样适用各自包内许可。构建和测试所需的 .NET SDK 不随本仓库分发。

## 未随仓库分发的第三方材料

- **MCHOSE 网页驱动**：`tools/web_oracle/` 只保留来源说明和已移植到
  `keyboard_protocol.py` 的结论摘要；原始 bundle 未随仓库分发。页面与资源的使用受厂商条款约束。
  MCHOSE 官网：<https://www.mchose.com.cn/>。
- **LibreHardwareMonitor**：K87SPanel 与 legacy 桥接脚本仅读取本机
  `http://localhost:8085/data.json`；其二进制包未随仓库分发，需自行从项目官方渠道获取。
- **STM32CubeIDE / STM32CubeProgrammer / ST-LINK 工具 / 厂商手册**：未随仓库分发，
  请从 ST 官方渠道获取：<https://www.st.com/>。

## 许可文本来源

- Apache License 2.0：`LICENSES/Apache-2.0.txt`（取自仓库内 CMSIS `LICENSE.txt`）。
- MIT（.NET Foundation and Contributors）：`LICENSES/System.IO.Ports-MIT.txt`
  与 `LICENSES/xunit-LICENSE.txt`。
- BSD-3-Clause（STMicroelectronics）：`LICENSES/BSD-3-Clause.txt`。
- ST SLA0044 Rev5/February 2018：`LICENSES/ST-SLA0044.txt`。
- CERN-OHL-W-2.0：`PCB/LICENSE`、`外壳/LICENSE`。
- CC BY-SA 4.0：`docs/LICENSE`（来源：<https://creativecommons.org/licenses/by-sa/4.0/legalcode>）。
