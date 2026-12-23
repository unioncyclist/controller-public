/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    panel_keys.c
  * @brief   面板按键输入层：六个按钮的 5 ms 消抖扫描 + "按下沿"事件。
  *
  * 只依赖 HAL_GetTick()/GPIO 读，不碰 .ioc 外设配置：
  *   按钮全部由 main.c 的 MX_GPIO_Init() 配成输入（外部上拉、低电平有效），
  *   这里不改上下拉，只做扫描 → 3 次一致消抖 → 生成按下沿事件。
  *
  * 事件消费方：panel_demo.c 用 PANEL_KEY_B4（PB12）切换显示的数据类型；
  * 其它按键暂时只打印/计数，为后续"旋钮/按钮控制"步骤保留。
  ******************************************************************************
  */
/* USER CODE END Header */

#include "panel_keys.h"
#include "adc_demo.h"
#include "main.h"

#include <stdio.h>
#include <string.h>

/* 串口打印闸门：g_serial_only_adc=1 时按键日志静默（调试 A0 用），扫描照常。 */
#define KEY_PRINTF(...) do { if (g_serial_only_adc == 0u) { printf(__VA_ARGS__); } } while (0)

#define PANEL_KEY_SCAN_MS     5u   /* 扫描周期 */
#define PANEL_KEY_DEBOUNCE    3u   /* 连续 3 次采样一致才认，约 15 ms */

#define PANEL_KEYS_MAGIC  0x5345594Bu   /* 'K' 'Y' 'E' 'S' */

typedef struct
{
  GPIO_TypeDef *port;
  uint16_t      pin;
  const char   *name;
} panel_key_pin_t;

/* 顺序必须与 PANEL_KEY_B1..B6 一致 */
static const panel_key_pin_t s_keys[PANEL_KEY_COUNT] =
{
  { GPIOB, GPIO_PIN_7,  "B1" },   /* E1 自带按钮 */
  { GPIOB, GPIO_PIN_6,  "B2" },   /* E2 自带按钮 */
  { GPIOA, GPIO_PIN_10, "B3" },   /* E3 自带按钮 */
  { GPIOB, GPIO_PIN_12, "B4" },   /* 普通按钮 PB12：显示类型切换 */
  { GPIOB, GPIO_PIN_13, "B5" },   /* 普通按钮 PB13 */
  { GPIOB, GPIO_PIN_14, "B6" },   /* 普通按钮 PB14 */
};

volatile panel_keys_diag_t panel_keys_diag;
volatile uint32_t          panel_keys_debug_press;
volatile uint32_t          panel_keys_debug_mask;

static uint8_t  s_stable[PANEL_KEY_COUNT];    /* 消抖后的状态：1 = 按下 */
static uint8_t  s_samples[PANEL_KEY_COUNT];   /* 连续与 s_stable 不同的采样数 */
static uint8_t  s_pending;                    /* 尚未被取走的按下沿 */
static uint32_t s_last_scan_tick;

/* 外部上拉在按钮模块上 + 按钮接地 -> 低电平 = 按下 */
static uint8_t panel_key_is_down(const panel_key_pin_t *key)
{
  return (HAL_GPIO_ReadPin(key->port, key->pin) == GPIO_PIN_RESET) ? 1u : 0u;
}

/* PB12/PB13/PB14 补内部上拉（约 40kΩ）作兜底：
 * 三个普通按钮的 10k 外部上拉在按钮模块上，模块没插/排线松时引脚悬空，
 * 实测会在高低之间漂（2026-11-18 SWD 读 GPIOB_IDR 看到 0x8FC3/0xFFC3 交替），
 * 从而产生假按键、把显示类型切走。内部上拉与外部上拉并联没有副作用，
 * 按钮按下时仍被拉到 GND，低电平有效。B1..B3 在编码器板上、上拉正常，不动。 */
static void panel_keys_input_pullups(void)
{
  GPIO_InitTypeDef gpio = {0};

  gpio.Pin  = GPIO_PIN_12 | GPIO_PIN_13 | GPIO_PIN_14;
  gpio.Mode = GPIO_MODE_INPUT;
  gpio.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOB, &gpio);
}

void panel_keys_init(void)
{
  uint32_t i;

  (void)memset((void *)&panel_keys_diag, 0, sizeof(panel_keys_diag));
  panel_keys_diag.magic = PANEL_KEYS_MAGIC;
  s_pending = 0u;
  panel_keys_debug_press = 0u;
  panel_keys_debug_mask  = 0u;

  panel_keys_input_pullups();

  /* 上电时按住的按钮只记为初始状态，不产生按下沿 */
  for (i = 0u; i < PANEL_KEY_COUNT; i++)
  {
    s_stable[i]              = panel_key_is_down(&s_keys[i]);
    s_samples[i]             = 0u;
    panel_keys_diag.state[i] = s_stable[i];
  }

  KEY_PRINTF("\r\n[BOOT] keys: B1=PB7 B2=PB6 B3=PA10 B4=PB12 B5=PB13 B6=PB14, active low, 5ms scan/3-sample debounce\r\n");
  KEY_PRINTF("[BOOT] B4 switches panel data type (load %% <-> power W); others scanned only\r\n");

  s_last_scan_tick = HAL_GetTick();
}

void panel_keys_poll(void)
{
  uint32_t now = HAL_GetTick();
  uint32_t i;

  /* SWD 调试注入：写非 0 值 = 模拟一次 B4 按下（不改变物理按键状态） */
  if (panel_keys_debug_press != 0u)
  {
    panel_keys_debug_press = 0u;
    panel_keys_diag.debug_press_count++;
    s_pending |= PANEL_KEY_B4;
    KEY_PRINTF("[KEY] B4 DOWN (debug inject)\r\n");
  }

  /* SWD 调试注入（2026-11-19）：位掩码，可注入任意按钮的按下沿（读完即清零）。
   * 例：0x01 = B1，0x04 = B3，0x03 = B1+B2。 */
  if (panel_keys_debug_mask != 0u)
  {
    uint8_t mask = (uint8_t)(panel_keys_debug_mask & 0x3Fu);

    panel_keys_debug_mask = 0u;
    panel_keys_diag.debug_press_count++;
    s_pending |= mask;
    KEY_PRINTF("[KEY] inject mask 0x%02X\r\n", (unsigned)mask);
  }

  if ((now - s_last_scan_tick) < PANEL_KEY_SCAN_MS)
  {
    return;
  }
  s_last_scan_tick = now;
  panel_keys_diag.scan_count++;

  for (i = 0u; i < PANEL_KEY_COUNT; i++)
  {
    uint8_t down = panel_key_is_down(&s_keys[i]);

    if (down != s_stable[i])
    {
      s_samples[i]++;
      if (s_samples[i] >= PANEL_KEY_DEBOUNCE)
      {
        s_stable[i]              = down;
        s_samples[i]             = 0u;
        panel_keys_diag.state[i] = down;

        if (down != 0u)
        {
          panel_keys_diag.press_count[i]++;
          panel_keys_diag.last_press_tick = now;
          s_pending |= (uint8_t)(1u << i);
          KEY_PRINTF("[KEY] %s DOWN\r\n", s_keys[i].name);
        }
        else
        {
          panel_keys_diag.release_count[i]++;
          KEY_PRINTF("[KEY] %s UP\r\n", s_keys[i].name);
        }
      }
    }
    else
    {
      s_samples[i] = 0u;
    }
  }
}

uint8_t panel_keys_take_pressed(void)
{
  uint8_t pressed = s_pending;

  s_pending = 0u;
  return pressed;
}
