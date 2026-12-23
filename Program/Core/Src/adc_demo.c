/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    adc_demo.c
  * @brief   A0（PA0 = ADC1_IN0）光敏电阻分压 ADC 读数 demo。
  *
  * - 引脚/通道：PA0=ADC1_IN0，.ioc 里已经配好（HAL_ADC_MspInit 把 PA0 设成模拟输入）；
  * - 采样时间：.ioc 里是 1.5 周期，对光敏电阻分压这种高源阻抗太短，本文件在代码里
  *   改成 239.5 周期（ADC 时钟 12 MHz → 单次约 21 µs），避免采样不足读数偏低；
  * - 校准：STM32F1 的 HAL_ADC_Init() 不做自校准，必须显式调
  *   HAL_ADCEx_Calibration_Start()，否则读数有几十个 LSB 的固定偏差；
  * - 输出：每 500 ms 采 16 次，打印 raw/avg/mv/min/max，走 USART3 + USB CDC。
  *
  * 打印的 mv 是 PA0 引脚电压（raw/4095 × 3300 mV）；
  * 光敏电阻在分压高端还是低端决定"变亮时电压升还是降"，固件不做假设。
  ******************************************************************************
  */
/* USER CODE END Header */

#include "adc_demo.h"
#include "main.h"

#include <stdio.h>
#include <string.h>

/* 串口输出闸门：1 = 只保留 ADC 的 [A0] 行；0 = 面板的 [BOOT]/[PANEL] 行也打印。
 * 2026-11-12 数码管位置标定轮改回 0：输入层（EC11）没有启动，所以不会有
 * 旋钮/按钮日志；串口里是面板日志 + [A0] 行。要临时只看 ADC 时改回 1。 */
volatile uint8_t g_serial_only_adc = 0u;

/* 在 main.c 里定义的外设句柄（.ioc 生成，已初始化） */
extern ADC_HandleTypeDef hadc1;

/* 单次转换轮询超时：239.5 周期约 21 µs，2 ms 足够，异常时不卡死主循环 */
#define ADC_DEMO_POLL_TIMEOUT_MS  2u

volatile adc_demo_diag_t adc_diag;

static uint32_t s_last_tick;

/* 读一次 ADC（单次转换 + 轮询）。成功返回 1 并把结果写到 *out。 */
static uint8_t adc_read_once(uint16_t *out)
{
  if (HAL_ADC_Start(&hadc1) != HAL_OK)
  {
    adc_diag.err_count++;
    return 0u;
  }

  if (HAL_ADC_PollForConversion(&hadc1, ADC_DEMO_POLL_TIMEOUT_MS) != HAL_OK)
  {
    adc_diag.err_count++;
    (void)HAL_ADC_Stop(&hadc1);
    return 0u;
  }

  *out = (uint16_t)HAL_ADC_GetValue(&hadc1);
  (void)HAL_ADC_Stop(&hadc1);
  return 1u;
}

static void adc_print_banner(void)
{
  printf("\r\n[BOOT] A0 (PA0=ADC1_IN0) LDR divider: 12-bit ADC, Vref=%umV from USB-5V buck\r\n",
         (unsigned)ADC_DEMO_VREF_MV);
  printf("[BOOT] sampling=239.5 cycles (ADC clk 12MHz, ~21us/conv), %u samples averaged, print every %ums\r\n",
         (unsigned)ADC_DEMO_SAMPLES, (unsigned)ADC_DEMO_PERIOD_MS);
  printf("[BOOT] reading is PA0 pin voltage; light-up direction depends on LDR high/low side in divider\r\n");
}

void adc_demo_init(void)
{
  ADC_ChannelConfTypeDef cfg = {0};

  memset((void *)&adc_diag, 0, sizeof(adc_diag));
  adc_diag.magic = 0x30414441u;   /* "ADA0" */

  /* 采样时间在代码里改，不动 .ioc 生成的外设配置；PA0 仍是 .ioc 固定的 ADC1_IN0。 */
  cfg.Channel      = ADC_CHANNEL_0;
  cfg.Rank         = ADC_REGULAR_RANK_1;
  cfg.SamplingTime = ADC_SAMPLETIME_239CYCLES_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &cfg) != HAL_OK)
  {
    adc_diag.err_count++;
    printf("[A0] channel config failed\r\n");
    return;
  }

  /* F1 的 HAL_ADC_Init() 不做自校准；校准期间 ADC 自动使能，完成后保持使能。 */
  if (HAL_ADCEx_Calibration_Start(&hadc1) != HAL_OK)
  {
    adc_diag.err_count++;
    printf("[A0] calibration failed\r\n");
  }

  adc_print_banner();

  s_last_tick = HAL_GetTick();
}

void adc_demo_poll(void)
{
  uint32_t now = HAL_GetTick();
  uint32_t i;
  uint32_t count = 0u;
  uint32_t sum = 0u;
  uint16_t raw = 0u;
  uint16_t vmin = 0xFFFFu;
  uint16_t vmax = 0u;
  uint32_t avg;
  uint32_t mv;

  if ((now - s_last_tick) < ADC_DEMO_PERIOD_MS)
  {
    return;
  }
  s_last_tick = now;

  for (i = 0u; i < ADC_DEMO_SAMPLES; i++)
  {
    uint16_t v;

    if (adc_read_once(&v) == 0u)
    {
      continue;
    }
    raw = v;                 /* 最近一次单次转换 */
    sum += v;
    count++;
    if (v < vmin)
    {
      vmin = v;
    }
    if (v > vmax)
    {
      vmax = v;
    }
    adc_diag.sample_count++;
  }

  if (count == 0u)
  {
    adc_diag.print_count++;
    printf("[A0] t=%lums read failed err=%lu\r\n",
           (unsigned long)now, (unsigned long)adc_diag.err_count);
    return;
  }

  avg = sum / count;
  /* round(raw × Vref / 4095)：avg ≤ 4095、Vref = 3300，乘积约 1.35e7 远小于 2^32，
   * 用 32 位算就够。原先用 uint64_t 会把 __udivmoddi4（754 B）拉进固件，
   * 64 KB Flash 装不下新增的旋钮/按钮模块，这里改成 32 位（结果完全一致）。 */
  mv = (uint32_t)(((uint32_t)avg * (uint32_t)ADC_DEMO_VREF_MV + 2047u) / 4095u);

  adc_diag.raw  = raw;
  adc_diag.avg  = avg;
  adc_diag.min  = vmin;
  adc_diag.max  = vmax;
  adc_diag.mv   = mv;
  adc_diag.print_count++;

  printf("[A0] t=%lums raw=%u avg=%lu mv=%lu min=%u max=%u\r\n",
         (unsigned long)now, (unsigned)raw,
         (unsigned long)avg, (unsigned long)mv,
         (unsigned)vmin, (unsigned)vmax);
}
