/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    perf_link.c
  * @brief   PC → MCU 性能数据 USB CDC 串口链路：环形缓冲 + ASCII 行解析。
  *
  * 只依赖 HAL_GetTick()，不碰 USB/TIM 外设配置：
  *   - USB 中断里 perf_link_cdc_rx() 只把字节塞进 256 字节环形缓冲；
  *   - 主循环 perf_link_poll() 按 '$' 开头、'\n' 结尾拼行并解析 8 个整数；
  *   - 坏帧（格式错、超出范围）只累加 frames_bad，不更新显示。
  ******************************************************************************
  */
/* USER CODE END Header */

#include "perf_link.h"
#include "host_link.h"
#include "main.h"

#include <string.h>

#define PERF_LINK_MAGIC  0x50455246u   /* 'P' 'E' 'R' 'F' */
#define PERF_RING_SIZE   256u
#define PERF_LINE_MAX    64u
#define PERF_FIELD_COUNT 8u

volatile perf_link_state_t perf_state;

static uint8_t  s_ring[PERF_RING_SIZE];
static volatile uint16_t s_head;    /* 中断写 */
static volatile uint16_t s_tail;    /* 主循环读 */
static char     s_line[PERF_LINE_MAX];
static uint8_t  s_line_len;

void perf_link_init(void)
{
  memset((void *)&perf_state, 0, sizeof(perf_state));
  perf_state.magic = PERF_LINK_MAGIC;
  s_head = 0u;
  s_tail = 0u;
  s_line_len = 0u;
}

void perf_link_cdc_rx(const uint8_t *buf, uint32_t len)
{
  uint32_t i;

  perf_state.bytes_rx += len;

  for (i = 0u; i < len; i++)
  {
    uint16_t next = (uint16_t)((s_head + 1u) % PERF_RING_SIZE);

    if (next == s_tail)
    {
      perf_state.dropped++;
      continue;
    }
    s_ring[s_head] = buf[i];
    s_head = next;
  }
}

uint32_t perf_link_age_ms(void)
{
  if (perf_state.valid == 0u)
  {
    return 0xFFFFFFFFu;
  }
  return HAL_GetTick() - perf_state.last_rx_tick;
}

/* 解析一个 1..3 位十进制数；成功返回 1 并把指针推到数字之后 */
static uint8_t perf_parse_uint(const char **pp, uint32_t *out)
{
  const char *p = *pp;
  uint32_t v = 0u;
  uint8_t n = 0u;

  while ((*p >= '0') && (*p <= '9'))
  {
    if (n >= 3u)
    {
      return 0u;
    }
    v = (v * 10u) + (uint32_t)(*p - '0');
    p++;
    n++;
  }
  if (n == 0u)
  {
    return 0u;
  }
  *pp  = p;
  *out = v;
  return 1u;
}

/* 解析一行：$CT,CU,GT,GU,MU,VU,CP,GP */
static void perf_parse_line(const char *line)
{
  const char *p = line;
  uint32_t v[PERF_FIELD_COUNT];
  uint8_t i;

  if (*p != '$')
  {
    perf_state.frames_bad++;
    return;
  }
  p++;

  for (i = 0u; i < PERF_FIELD_COUNT; i++)
  {
    if (perf_parse_uint(&p, &v[i]) == 0u)
    {
      perf_state.frames_bad++;
      return;
    }
    if (i < (PERF_FIELD_COUNT - 1u))
    {
      if (*p != ',')
      {
        perf_state.frames_bad++;
        return;
      }
      p++;
    }
  }
  if (*p != '\0')
  {
    perf_state.frames_bad++;
    return;
  }

  /* 温度 0..999 °C，占用 0..100 %，功耗 0..999 W */
  if ((v[0] > 999u) || (v[2] > 999u) || (v[6] > 999u) || (v[7] > 999u) ||
      (v[1] > 100u) || (v[3] > 100u) || (v[4] > 100u) || (v[5] > 100u))
  {
    perf_state.frames_bad++;
    return;
  }

  perf_state.cpu_temp      = v[0];
  perf_state.cpu_load      = v[1];
  perf_state.gpu_temp      = v[2];
  perf_state.gpu_load      = v[3];
  perf_state.mem_load      = v[4];
  perf_state.vram_load     = v[5];
  perf_state.cpu_power     = v[6];
  perf_state.gpu_power     = v[7];
  perf_state.last_rx_tick  = HAL_GetTick();
  perf_state.valid         = 1u;
  perf_state.frames_ok++;
}

void perf_link_poll(void)
{
  while (s_tail != s_head)
  {
    char c = (char)s_ring[s_tail];

    s_tail = (uint16_t)((s_tail + 1u) % PERF_RING_SIZE);

    if ((c == '\n') || (c == '\r'))
    {
      if (s_line_len > 0u)
      {
        s_line[s_line_len] = '\0';
        /* `$` = 性能帧（本文件解析）；`!` = PC 状态/回执行（host_link 解析） */
        if (s_line[0] == '!')
        {
          host_link_parse_line(s_line);
        }
        else
        {
          perf_parse_line(s_line);
        }
        s_line_len = 0u;
      }
    }
    else if ((c == '$') || (c == '!'))
    {
      s_line[0] = c;
      s_line_len = 1u;
    }
    else if (s_line_len == 0u)
    {
      /* 还没遇到 '$'：丢掉行外字节 */
    }
    else if (s_line_len < (PERF_LINE_MAX - 1u))
    {
      s_line[s_line_len] = c;
      s_line_len++;
    }
    else
    {
      s_line_len = 0u;   /* 超长行丢弃，等下一个 '$' */
    }
  }
}
