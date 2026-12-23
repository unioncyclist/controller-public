/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    knob_input.c
  * @brief   三个 EC11 旋钮的输入层：TIM 编码器计数 → "格"事件。
  *
  * 只依赖 HAL + 在 main.c 里定义的外设句柄，不改 .ioc 外设配置：
  *   - 初始化时把 6 个编码器 A/B 脚改成内部上拉（板上没有外部上拉）；
  *   - HAL_TIM_Encoder_Start() 启动 TIM1/TIM2/TIM3 的编码器接口（.ioc 已是 TI1 模式）；
  *   - 主循环 5 ms 读一次计数器，按有符号 16 位差值展开（回绕安全），
  *     乘上各通道的方向符号后累加，再按"1 格 = 2 计数"折算成格数。
  *
  * 事件缓冲：格数先累加在 detents_pending[]，上层用 knob_input_take() 取走。
  * 快速旋转时一次可能取到多格（饱和 ±KNOB_TAKE_SAT），上层自己决定怎么合并。
  ******************************************************************************
  */
/* USER CODE END Header */

#include "knob_input.h"
#include "adc_demo.h"
#include "main.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* 串口打印闸门：g_serial_only_adc=1 时旋钮日志静默（调试 A0 用），扫描照常。 */
#define KNOB_PRINTF(...) do { if (g_serial_only_adc == 0u) { printf(__VA_ARGS__); } } while (0)

#define KNOB_MAGIC        0x424F4E4Bu   /* 'K' 'N' 'O' 'B' */
#define KNOB_SCAN_MS      5u            /* 扫描周期，与 panel_keys 一致 */

/* 在 main.c 里定义的外设句柄（.ioc 生成，已由 MX_TIMx_Init() 配成编码器模式） */
extern TIM_HandleTypeDef htim1;
extern TIM_HandleTypeDef htim2;
extern TIM_HandleTypeDef htim3;

typedef struct
{
  TIM_HandleTypeDef *htim;
  const char        *name;
  int8_t             dir;   /* 计数 → 格数的方向符号：+1 顺时针为正，-1 需取反 */
} knob_enc_t;

/* 通道顺序 = KNOB_CH_E1/E2/E3。方向：EC11 文档实测 E1/E2 顺时针计数为负、
 * E3 为正，这里统一成"顺时针 = 正"，上层不用再管方向差异。 */
static knob_enc_t s_enc[KNOB_CH_COUNT] =
{
  { &htim3, "E1", -1 },   /* E1 = TIM3  PB4/PB5 */
  { &htim2, "E2", -1 },   /* E2 = TIM2  PA15/PB3 */
  { &htim1, "E3",  1 },   /* E3 = TIM1  PA8/PA9 */
};

volatile knob_input_diag_t knob_diag;
volatile int32_t           knob_debug_step[KNOB_CH_COUNT];

static uint16_t s_last_raw[KNOB_CH_COUNT];      /* 上次读到的 TIM 计数器 */
static int32_t  s_counts[KNOB_CH_COUNT];        /* 符号统一后的累计计数 */
static int32_t  s_pending[KNOB_CH_COUNT];       /* 还没取走的格数 */
static uint32_t s_last_scan_tick;

/* 编码器 A/B 没有外部上拉：把 6 个输入脚改成内部上拉。
 * 只改上拉配置，输入模式/引脚分配仍以 .ioc 为准；按钮脚不在这里动。 */
static void knob_encoder_inputs_pullup(void)
{
  GPIO_InitTypeDef gpio = {0};

  gpio.Mode  = GPIO_MODE_INPUT;
  gpio.Pull  = GPIO_PULLUP;
  gpio.Speed = GPIO_SPEED_FREQ_LOW;

  gpio.Pin = GPIO_PIN_8 | GPIO_PIN_9;                 /* TIM1_CH1/CH2：E3 (PA8/PA9) */
  HAL_GPIO_Init(GPIOA, &gpio);

  gpio.Pin = GPIO_PIN_15;                             /* TIM2_CH1：E2 (PA15) */
  HAL_GPIO_Init(GPIOA, &gpio);

  gpio.Pin = GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5;    /* TIM2_CH2(E2 PB3) + TIM3_CH1/CH2(E1 PB4/PB5) */
  HAL_GPIO_Init(GPIOB, &gpio);
}

/* 把一次计数增量累加成"格"：计数按 ±dir 统一方向后累加，
 * 每 KNOB_COUNTS_PER_DETENT 个计数折 1 格，余数留在 s_counts 里等下一次。 */
static void knob_add_counts(uint8_t ch, int16_t delta)
{
  int32_t detents;

  s_counts[ch] += (int32_t)delta * (int32_t)s_enc[ch].dir;
  knob_diag.counts_sum[ch] = s_counts[ch];

  detents = s_counts[ch] / KNOB_COUNTS_PER_DETENT;
  if (detents != 0)
  {
    s_counts[ch] -= detents * KNOB_COUNTS_PER_DETENT;
    s_pending[ch] += detents;
    knob_diag.detents_total[ch]   += detents;
    knob_diag.detents_pending[ch]  = s_pending[ch];
    KNOB_PRINTF("[%s] %+d det, total=%ld\r\n",
                s_enc[ch].name, (int)detents,
                (long)knob_diag.detents_total[ch]);
  }
}

void knob_input_init(void)
{
  uint32_t i;

  (void)memset((void *)&knob_diag, 0, sizeof(knob_diag));
  knob_diag.magic = KNOB_MAGIC;

  for (i = 0u; i < KNOB_CH_COUNT; i++)
  {
    knob_debug_step[i] = 0;
    s_pending[i]       = 0;
    s_counts[i]        = 0;
  }

  knob_encoder_inputs_pullup();

  for (i = 0u; i < KNOB_CH_COUNT; i++)
  {
    knob_enc_t *enc = &s_enc[i];

    if (HAL_TIM_Encoder_Start(enc->htim, TIM_CHANNEL_ALL) != HAL_OK)
    {
      KNOB_PRINTF("[ERR] %s encoder start failed\r\n", enc->name);
    }
    __HAL_TIM_SET_COUNTER(enc->htim, 0u);
    s_last_raw[i]                 = (uint16_t)__HAL_TIM_GET_COUNTER(enc->htim);
    knob_diag.counts_raw[i]       = s_last_raw[i];
  }


  s_last_scan_tick = HAL_GetTick();
}

void knob_input_poll(void)
{
  uint32_t now = HAL_GetTick();
  uint32_t i;

  /* SWD 调试注入：写非 0 值 = 给该通道注入若干格（不改变硬件计数） */
  for (i = 0u; i < KNOB_CH_COUNT; i++)
  {
    int32_t step = knob_debug_step[i];

    if (step != 0)
    {
      knob_debug_step[i] = 0;
      knob_diag.debug_step_count++;
      s_pending[i]                  += step;
      knob_diag.detents_total[i]    += step;
      knob_diag.detents_pending[i]   = s_pending[i];
      KNOB_PRINTF("[%s] %+ld det (inject)\r\n", s_enc[i].name, (long)step);
    }
  }

  if ((now - s_last_scan_tick) < KNOB_SCAN_MS)
  {
    return;
  }
  s_last_scan_tick = now;
  knob_diag.scan_count++;

  for (i = 0u; i < KNOB_CH_COUNT; i++)
  {
    uint16_t raw   = (uint16_t)__HAL_TIM_GET_COUNTER(s_enc[i].htim);
    int16_t  delta = (int16_t)(raw - s_last_raw[i]);

    s_last_raw[i]           = raw;
    knob_diag.counts_raw[i] = raw;

    if (delta != 0)
    {
      knob_add_counts((uint8_t)i, delta);
    }
  }
}

int8_t knob_input_take(uint8_t ch)
{
  int32_t pending;

  if (ch >= KNOB_CH_COUNT)
  {
    return 0;
  }

  pending = s_pending[ch];
  if (pending == 0)
  {
    return 0;
  }

  s_pending[ch] = 0;
  knob_diag.detents_pending[ch] = 0;

  if (pending > KNOB_TAKE_SAT)
  {
    pending = KNOB_TAKE_SAT;
    knob_diag.sat_count++;
  }
  else if (pending < -KNOB_TAKE_SAT)
  {
    pending = -KNOB_TAKE_SAT;
    knob_diag.sat_count++;
  }

  return (int8_t)pending;
}
