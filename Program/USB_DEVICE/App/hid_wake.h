#ifndef HID_WAKE_H
#define HID_WAKE_H

#include "usbd_def.h"

#define HID_WAKE_REPORT_SIZE 3U
#define HID_WAKE_REPORT_DESC_SIZE 50U
extern USBD_ClassTypeDef HidWakeClass;
#ifdef STM32_HID_WAKE_STANDALONE
#define HID_WAKE_EP_IN 0x81U
#define HID_WAKE_INTERFACE 0U
extern USBD_DescriptorsTypeDef HidWakeDescriptors;
#endif
#ifndef STM32_HID_WAKE_STANDALONE
#define HID_WAKE_EP_IN 0x83U
#define HID_WAKE_INTERFACE 2U
void hid_wake_start(USBD_HandleTypeDef *dev);
void hid_wake_cancel(void);
#endif

/* Main loop, elapsed times in HAL_GetTick() milliseconds. */
void hid_wake_poll(USBD_HandleTypeDef *dev, uint8_t trigger_low);
/* Finish electrical resume pulses on time even if the panel loop stalls. */
void hid_wake_tick(USBD_HandleTypeDef *dev);
/* USB interrupt; called before any further USB work on suspend. */
void hid_wake_on_suspend(USBD_HandleTypeDef *dev);
#ifndef STM32_HID_WAKE_STANDALONE
/* 0 = 抑制 HID 鼠标唤醒（游戏模式 `!G,1`）：不排队移动、不驱动远程唤醒；
 * 1 = 恢复正常。只改行为，不改描述符/端点。 */
void hid_wake_set_enabled(uint8_t en);
#endif

#endif
