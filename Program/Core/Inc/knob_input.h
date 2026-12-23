/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    knob_input.h
  * @brief   三个 EC11 旋钮的输入层：TIM 编码器计数 → "格"事件。
  *
  * 硬件（与 `测试.ioc` 一致，见 Program/README.md）：
  *   E1 = TIM3  A=PB4  B=PB5   自带按钮 B1 = PB7
  *   E2 = TIM2  A=PA15 B=PB3   自带按钮 B2 = PB6
  *   E3 = TIM1  A=PA8  B=PA9   自带按钮 B3 = PA10
  *   编码器 A/B 没有外部上拉（用户 2026-11-10 确认），本文件在初始化时改成
  *   内部上拉；按钮不在这里扫（按钮消抖统一由 panel_keys 负责）。
  *
  * 计数语义（EC11 文档实测）：
  *   - `.ioc` 里三个 TIM 都是 TIM_ENCODERMODE_TI1（x2 计数），**1 格 = 2 计数**；
  *   - 用户视角顺时针：E1/E2 计数为负、E3 为正 → 本层给每个通道加 ±1 符号位，
  *     统一成 **顺时针 = 正格数**，上层不用再关心方向差异；
  *   - 16 位计数器按有符号差值展开，回绕不会出错。
  *
  * 上层用 knob_input_take() 取走"自上次调用以来的格数"，取走后清零。
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __KNOB_INPUT_H
#define __KNOB_INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* 编码器通道数，顺序与 s_enc[] 一致 */
#define KNOB_CH_COUNT 3u

#define KNOB_CH_E1 0u   /* TIM3：PB4=TIM3_CH1，PB5=TIM3_CH2 */
#define KNOB_CH_E2 1u   /* TIM2：PA15=TIM2_CH1，PB3=TIM2_CH2 */
#define KNOB_CH_E3 2u   /* TIM1：PA8=TIM1_CH1，PA9=TIM1_CH2 */

/* x2 编码器模式：EC11 一格 = 一个完整 A/B 周期 = 2 个计数 */
#define KNOB_COUNTS_PER_DETENT 2

/* 单次 knob_input_take() 的饱和值：快速旋转时上层看到的是一批格数，
 * 超过这个值就按这个值算（避免 int8 溢出，也避免一次刷太多命令）。 */
#define KNOB_TAKE_SAT 8

/* SWD 诊断块：串口不通时用 ST-Link 直接读 RAM（小端）。
 * 地址：arm-none-eabi-nm Debug/测试.elf | grep knob_diag */
typedef struct
{
  uint32_t magic;              /* 0x424F4E4B，字节 'K' 'N' 'O' 'B' */
  uint32_t scan_count;         /* 5 ms 扫描轮数 */
  uint32_t counts_raw[KNOB_CH_COUNT];   /* 最近一次读到的 TIM 计数器原值 */
  int32_t  counts_sum[KNOB_CH_COUNT];   /* 符号统一、未折算成格的累计计数 */
  int32_t  detents_total[KNOB_CH_COUNT];/* 累计格数（顺时针为正） */
  int32_t  detents_pending[KNOB_CH_COUNT];/* 还没被上层取走的格数 */
  uint32_t debug_step_count;   /* SWD 注入的次数 */
  uint32_t sat_count;          /* 取走时被饱和的次数 */
} knob_input_diag_t;

extern volatile knob_input_diag_t knob_diag;

/* SWD 调试钩子：写非 0 值 = 给该通道注入若干格（固件读完即清零）。
 * 手边不方便转旋钮、或 USB 串口没枚举时用它验证上层状态机。 */
extern volatile int32_t knob_debug_step[KNOB_CH_COUNT];

/* 打开编码器输入上拉、启动 TIM1/TIM2/TIM3 编码器接口、清零计数。 */
void knob_input_init(void);

/* 主循环轮询：5 ms 读一次三个 TIM 计数器，折算成格数累加到取走缓冲。 */
void knob_input_poll(void);

/* 取走自上次调用以来该通道的格数（顺时针为正），取走后清零。 */
int8_t knob_input_take(uint8_t ch);

#ifdef __cplusplus
}
#endif

#endif /* __KNOB_INPUT_H */
