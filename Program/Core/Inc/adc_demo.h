/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    adc_demo.h
  * @brief   A0（PA0 = ADC1_IN0）光敏电阻分压 ADC 读数 demo：串口打印读数与毫伏。
  *
  * 硬件（2026-11-12）：
  *   - PA0 接光敏电阻分压中点，12 位 ADC（0..4095），Vref = 3V3（USB 5V 降压）；
  *   - PA0=ADC1_IN0 已经在 .ioc 里配好（MX_ADC1_Init + HAL_ADC_MspInit 把 PA0 设为
  *     模拟输入），本文件不改外设配置，只在代码里把采样时间加长；
  *   - 打印复用 ec11_demo.c 的 printf 重定向：USART3(PB10) 和 USB CDC 两路同时输出。
  *
  * 打印格式（全部 ASCII，方便串口助手/脚本）：
  *   [BOOT] ...                                          上电横幅（配置说明）
  *   [A0] t=...ms raw=... avg=... mv=... min=... max=...  每 500 ms 一行
  *
  * 读数是 PA0 的引脚电压，不是光敏电阻本身的阻值：
  *   raw/mv 变大还是变小取决于分压里光敏电阻在高端还是低端，方向待实机确认。
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __ADC_DEMO_H
#define __ADC_DEMO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* 串口输出闸门：1 = 只输出 ADC 的 [A0] 行（面板/EC11 日志静默）；
 * 0 = 面板日志也打印。当前为 0（2026-11-12 位置标定轮），输入层未启动，
 * 所以串口里只有面板日志和 [A0] 行，不会有旋钮/按钮事件。
 * 实现见 ec11_demo.c / panel_demo.c 里的 EC11_PRINTF / PANEL_PRINTF 宏。 */
extern volatile uint8_t g_serial_only_adc;

/* 每次打印取 16 次转换的平均，顺带给出 min/max 看抖动 */
#define ADC_DEMO_SAMPLES       16u
/* 打印周期（毫秒）：500 ms 一行，两路串口都不刷屏 */
#define ADC_DEMO_PERIOD_MS     500u
/* Vref：板上 3V3 来自 USB 5V 降压电路（与面板 demo 同一路供电） */
#define ADC_DEMO_VREF_MV       3300u

/* SWD 诊断块：串口不通时用 ST-Link 直接读 RAM，字段均为小端。
 * 符号名固定为 adc_diag，取地址：arm-none-eabi-nm Debug/测试.elf | grep adc_diag */
typedef struct
{
  uint32_t magic;          /* 0x30414441，字节 'A' 'D' 'A' '0' */
  uint32_t sample_count;   /* 累计成功转换次数 */
  uint32_t print_count;    /* 累计打印行数 */
  uint32_t raw;            /* 最近一次单次转换值 0..4095 */
  uint32_t avg;            /* 最近一次 16 次平均 0..4095 */
  uint32_t min;            /* 最近一次 16 次里的最小值 */
  uint32_t max;            /* 最近一次 16 次里的最大值 */
  uint32_t mv;             /* avg 换算出的引脚电压（mV） */
  uint32_t err_count;      /* 通道配置/校准/转换失败次数 */
} adc_demo_diag_t;

extern volatile adc_demo_diag_t adc_diag;

/* 初始化：加长采样时间 → ADC 自校准 → 打印横幅。
 * 必须在 MX_ADC1_Init() 之后、ec11_demo_init() 之前调用（打印横幅要用串口）。 */
void adc_demo_init(void);

/* 主循环轮询：每 500 ms 采 16 次求平均并打印一行 [A0]。
 * 单次转换带 2 ms 超时，失败只累加 err_count，不阻塞其他功能。 */
void adc_demo_poll(void);

#ifdef __cplusplus
}
#endif

#endif /* __ADC_DEMO_H */
