/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    presence_link.c
  * @brief   PB1 读 LD2410D 的 OUT 电平（GPIO 逻辑输入）并串口打印。
  *
  * - 引脚：PB1，GPIO_MODE_INPUT + 内部下拉。传感器 OUT 高有效（有人 = 1，无人 = 0）；
  *   下拉是为了传感器没上电/线松时稳定读到 0（无人），不会悬空乱跳。
  * - 消抖：10 ms 采样一次，连续 3 次与稳定值不同才翻转（≈30 ms），滤掉上电/插拔抖动。
  * - 输出：printf 同时走 USART3(PB10) 和 USB CDC（_write 在 ec11_demo.c 里两路重定向）：
  *     [PRES] PB1 = ...            上电横幅，打印引脚/极性/周期
  *     [PRES] t=...ms out=1 chg=2  1 s 心跳，也是状态翻转时立刻插的一行；
  *                                 out = 消抖后电平（1 = 有人），chg = 累计翻转次数
  *
  * 为什么在 USER CODE 里自己初始化 GPIO：.ioc 里 PB1 已经配成 GPIO_Input
  * （标签 LD2410_OUT，NOPULL），但下拉要在代码里加；在 USER CODE 段初始化
  * 重新生成代码不会被覆盖，也不动现有外设配置。
  ******************************************************************************
  */
/* USER CODE END Header */

#include "presence_link.h"
#include "main.h"

#include <stdio.h>

#define PRES_PORT   GPIOB
#define PRES_PIN    GPIO_PIN_1

static uint8_t  s_level;         /* 消抖后的电平：1 = 有人 */
static uint8_t  s_hold;          /* 连续与 s_level 不同的采样数 */
static uint32_t s_last_sample;   /* 上次采样 tick */
static uint32_t s_last_print;    /* 上次心跳打印 tick */
static uint32_t s_changes;       /* 累计翻转次数 */

/* 读一次原始电平：1 = 高（有人），0 = 低（无人）。 */
static uint8_t presence_raw(void)
{
  return (HAL_GPIO_ReadPin(PRES_PORT, PRES_PIN) == GPIO_PIN_SET) ? 1u : 0u;
}

void presence_link_init(void)
{
  GPIO_InitTypeDef io = {0};

  io.Pin   = PRES_PIN;
  io.Mode  = GPIO_MODE_INPUT;
  io.Pull  = GPIO_PULLDOWN;
  io.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(PRES_PORT, &io);

  s_level       = presence_raw();
  s_hold        = 0u;
  s_changes     = 0u;
  s_last_sample = HAL_GetTick();
  s_last_print  = s_last_sample;

  printf("\r\n[PRES] PB1 = LD2410 OUT (input, pull-down), high=presence, sample=%ums, print=%ums\r\n",
         (unsigned)PRESENCE_SAMPLE_MS, (unsigned)PRESENCE_PRINT_MS);
}

void presence_link_poll(void)
{
  uint32_t now = HAL_GetTick();
  uint8_t raw;

  if ((now - s_last_sample) < PRESENCE_SAMPLE_MS)
  {
    return;
  }
  s_last_sample = now;

  raw = presence_raw();
  if (raw != s_level)
  {
    if (++s_hold >= PRESENCE_DEBOUNCE_N)
    {
      s_level = raw;
      s_hold  = 0u;
      s_changes++;
      /* 翻转时立刻打一行，不等心跳周期 */
      printf("[PRES] t=%lums out=%u chg=%lu\r\n",
             (unsigned long)now, (unsigned)s_level, (unsigned long)s_changes);
    }
  }
  else
  {
    s_hold = 0u;
  }

  if ((now - s_last_print) >= PRESENCE_PRINT_MS)
  {
    s_last_print = now;
    printf("[PRES] t=%lums out=%u chg=%lu\r\n",
           (unsigned long)now, (unsigned)s_level, (unsigned long)s_changes);
  }
}

/* 语义层的唯一入口：返回消抖后的电平（1 = 有人）。只读，不改变状态。 */
uint8_t presence_link_level(void)
{
  return s_level;
}
