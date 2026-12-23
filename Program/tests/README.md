# 固件 host 测试

本目录的 C 测试在 PC 上模拟 USB/HAL 边界，不烧录、不访问硬件，也不参与 CubeIDE
固件构建。需要支持 C11 的主机编译器（如 `gcc`/`cc`，Windows 可用 MSYS2/MinGW 或
`zig cc`）。`usbd_conf.h` 是仅供这些测试使用的主机替身，不是固件配置。

在仓库根目录执行（PowerShell）：

```powershell
New-Item -ItemType Directory -Force .tmp | Out-Null

# USB 复合类：CDC + HID 接口/端点边界与描述符
gcc -std=c11 -Wall -Wextra -Werror `
  -I "Program/USB_DEVICE/App" `
  -I "Program/tests" `
  -I "Program/Middlewares/ST/STM32_USB_Device_Library/Core/Inc" `
  -I "Program/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc" `
  "Program/tests/test_usbd_composite.c" `
  "Program/USB_DEVICE/App/usbd_composite.c" `
  -o ".tmp/test_usbd_composite.exe"
& ".tmp/test_usbd_composite.exe"

# HID 唤醒类：描述符、去抖、报告计数/间隔、suspend/resume/reset
gcc -std=c11 -Wall -Wextra -Werror -DSTM32_HID_WAKE_STANDALONE `
  -I "Program/USB_DEVICE/App" `
  -I "Program/tests" `
  -I "Program/Middlewares/ST/STM32_USB_Device_Library/Core/Inc" `
  "Program/USB_DEVICE/App/hid_wake.c" `
  "Program/tests/test_hid_wake.c" `
  -o ".tmp/test_hid_wake.exe"
& ".tmp/test_hid_wake.exe"
```

两项测试成功时退出码为 0；HID 测试会打印
`HID descriptors, debounce, report count/spacing, suspend/resume and reset: OK`。
它们不属于根目录的 106 项 Python 单元测试，也不替代 STM32 实机验收。
