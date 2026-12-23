/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    panel_keys.h
  * @brief   面板按键输入层：六个按钮的 5 ms 消抖扫描 + "按下沿"事件。
  *
  * 现状（2026-11-18）：只有 **PB12（B4）** 被显示层使用——切换数码管显示的
  * 数据类型（占用率 ⇄ 功耗）。B1..B3、B5、B6 只扫描/计数，留给后续
  * "逐步添加按钮和旋钮控制"的下一步，不影响当前显示。
  *
  * 硬件（见 Program/README.md）：
  *   B1 = PB7（E1 自带按钮）  B2 = PB6（E2）  B3 = PA10（E3）
  *   B4 = PB12              B5 = PB13       B6 = PB14
  *   六个按钮板上都有外部上拉、低电平有效；B1..B3 的上拉正常，PB12/PB13/PB14
  *   在按钮模块没接好时会悬空（实测会随机读到低电平），所以本文件给这三个脚
  *   补内部上拉兜底；引脚分配/输入模式仍以 main.c 的 MX_GPIO_Init() 为准。
  *
 * 消抖沿用 EC11 bring-up 的轻量滤波：5 ms 扫描一次，连续 3 次采样一致才认（≈15 ms）。
  * 事件是 **按下沿（DOWN）** 的位掩码，由 panel_keys_take_pressed() 取走并清零；
  * 松开只在诊断块里计数。
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __PANEL_KEYS_H
#define __PANEL_KEYS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* 按键位掩码：B1..B3 = 三个编码器自带按钮，B4..B6 = PB12/PB13/PB14 普通按钮 */
#define PANEL_KEY_B1   0x01u
#define PANEL_KEY_B2   0x02u
#define PANEL_KEY_B3   0x04u
#define PANEL_KEY_B4   0x08u   /* PB12：显示数据类型切换（占用率 ⇄ 功耗） */
#define PANEL_KEY_B5   0x10u
#define PANEL_KEY_B6   0x20u

#define PANEL_KEY_COUNT 6u

/* SWD 诊断块：串口不通时用 ST-Link 直接读 RAM（小端）。
 * 取地址：arm-none-eabi-nm Debug/测试.elf | grep panel_keys_diag */
typedef struct
{
  uint32_t magic;                         /* 0x5345594B，字节 'K' 'Y' 'E' 'S' */
  uint32_t scan_count;                    /* 5 ms 扫描轮数 */
  uint32_t press_count[PANEL_KEY_COUNT];  /* 消抖后的按下次数 */
  uint32_t release_count[PANEL_KEY_COUNT];/* 消抖后的松开次数 */
  uint32_t debug_press_count;             /* SWD 注入的按下次数（不计入物理按键） */
  uint8_t  state[PANEL_KEY_COUNT];        /* 1 = 当前按下 */
  uint8_t  pad[2];
  uint32_t last_press_tick;               /* 最近一次按下沿的 HAL_GetTick() */
} panel_keys_diag_t;

extern volatile panel_keys_diag_t panel_keys_diag;

/* SWD 调试钩子：手边不方便按键、或 USB 串口没枚举时，用 ST-Link 写一个非 0 值
 * 注入一次 B4 按下（固件读完即清零）。正常运行时保持 0，不影响物理按键。 */
extern volatile uint32_t panel_keys_debug_press;

/* SWD 调试钩子（2026-11-19）：写 PANEL_KEY_Bx 位掩码 = 注入对应按钮的按下沿，
 * 可以一次注入多个（如 0x01 = B1、0x04 = B3、0x03 = B1+B2）。读完即清零。
 * 与上面的 panel_keys_debug_press 并存：那个沿用"非 0 = B4"的旧语义。 */
extern volatile uint32_t panel_keys_debug_mask;

/* 记录上电时的按键状态（按住的按钮不产生"按下沿"），打印启动横幅。 */
void panel_keys_init(void);

/* 主循环轮询：5 ms 扫描一次；处理 SWD 调试注入；有按下/松开沿时更新诊断块并打印。 */
void panel_keys_poll(void);

/* 取走自上次调用以来所有"按下沿"的位掩码（PANEL_KEY_Bx），取走后清零。 */
uint8_t panel_keys_take_pressed(void);

#ifdef __cplusplus
}
#endif

#endif /* __PANEL_KEYS_H */
