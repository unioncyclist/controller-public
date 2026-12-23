/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    ec11_demo.c
  * @brief   EC11 编码器 + 按钮输入演示（只依赖 HAL，不改 CubeMX 外设配置）。
  *
  * - 编码器：用 .ioc 里已经配好的 TIM1/TIM2/TIM3 编码器接口（TI1 模式）读计数。
  * - 按钮：普通 GPIO 输入 + 轻量软件滤波（3 次采样 ≈ 15 ms，外部上拉、低电平有效）。
  *   共 6 个：B1-B3 = 编码器自带，B4-B6 = PB12/PB13/PB14 普通按钮。
  * - 输出：printf 同时写两路——USART3(PB10) 115200 8N1 和 USB CDC 虚拟串口；
  *   USB 收到什么就回发什么（回环），用来验证电脑侧双向通信。
  *
  * 打印格式（全部 ASCII，方便任意串口助手/脚本）：
  *   [BOOT] ...                                    上电横幅，含通道映射
  *   [E1] d=+2 cnt=2 raw=2                         编码器计数变化（d = 本次增量）
  *   [B1] DOWN / [B1] UP                           按钮按下 / 松开（B1..B6）
  *   [STAT] t=12345ms E1=2 E2=0 E3=-4 | B1=UP ...  1 s 一次心跳
  ******************************************************************************
  */
/* USER CODE END Header */

#include "ec11_demo.h"
#include "adc_demo.h"
#include "main.h"
#include "usb_device.h"
#include "usbd_cdc_if.h"

#include <stdio.h>
#include <string.h>
/* 串口打印闸门：g_serial_only_adc=1 时只输出 adc_demo 的 [A0] 行，
 * EC11 的横幅、事件、心跳、USB 回环提示全部静默（调试 A0 用）。 */
#define EC11_PRINTF(...) do { if (g_serial_only_adc == 0u) { printf(__VA_ARGS__); } } while (0)


/* 在 main.c 里定义的外设句柄 */
extern UART_HandleTypeDef huart3;
extern TIM_HandleTypeDef htim1;
extern TIM_HandleTypeDef htim2;
extern TIM_HandleTypeDef htim3;
/* USB 设备句柄（usb_device.c 里定义）；未枚举时 pClassData == NULL，
 * 直接调 CDC_Transmit_FS 会访问空指针，所以每次发送前都要判。 */
extern USBD_HandleTypeDef hUsbDeviceFS;

/* 编码器硬件映射（E1/E2/E3 与用户给的接线顺序一致） */
typedef struct
{
  TIM_HandleTypeDef *htim;      /* 编码器 TIM */
  const char        *enc_name;  /* "E1" */
} ec11_encoder_t;

/* 按钮映射：前三个是编码器自带的按钮，后三个是 PB12/PB13/PB14 普通按钮。
 * 以后加新按钮只需要在 s_btn[] 里加一行。 */
typedef struct
{
  GPIO_TypeDef *port;
  uint16_t      pin;
  const char   *name;
} ec11_button_t;

static ec11_encoder_t s_enc[EC11_CH_COUNT] =
{
  /* E1：PB4=TIM3_CH1  PB5=TIM3_CH2 */
  { &htim3, "E1" },
  /* E2：PA15=TIM2_CH1 PB3=TIM2_CH2 */
  { &htim2, "E2" },
  /* E3：PA8=TIM1_CH1  PA9=TIM1_CH2 */
  { &htim1, "E3" },
};

static const ec11_button_t s_btn[EC11_BTN_COUNT] =
{
  { GPIOB, GPIO_PIN_7,  "B1" },   /* E1 自带按钮 */
  { GPIOB, GPIO_PIN_6,  "B2" },   /* E2 自带按钮 */
  { GPIOA, GPIO_PIN_10, "B3" },   /* E3 自带按钮 */
  { GPIOB, GPIO_PIN_12, "B4" },   /* 普通按钮 PB12 */
  { GPIOB, GPIO_PIN_13, "B5" },   /* 普通按钮 PB13 */
  { GPIOB, GPIO_PIN_14, "B6" },   /* 普通按钮 PB14 */
};

volatile ec11_demo_diag_t ec11_diag;

static uint16_t s_last_raw[EC11_CH_COUNT];      /* 上次读到的 TIM 计数器 */
static int32_t  s_total[EC11_CH_COUNT];         /* 累计计数 */
static uint8_t  s_btn_stable[EC11_BTN_COUNT];   /* 消抖后的按下状态：1 = 按下 */
static uint8_t  s_btn_samples[EC11_BTN_COUNT];  /* 连续与 stable 不同的采样数 */
static uint32_t s_last_scan_tick;
static uint32_t s_last_heartbeat_tick;

#define EC11_SCAN_PERIOD_MS      5u    /* 编码器/按钮扫描周期 */
#define EC11_DEBOUNCE_SAMPLES    3u    /* 轻量滤波：连续 3 次采样一致才认，约 15 ms */
#define EC11_HEARTBEAT_MS     1000u    /* 心跳周期 */
#define EC11_CDC_RX_RING       256u    /* USB 回环缓冲大小 */

static uint8_t  s_cdc_ring[EC11_CDC_RX_RING];
static volatile uint16_t s_cdc_head;   /* 中断写 */
static volatile uint16_t s_cdc_tail;   /* 主循环读 */

/* USB CDC 是否已经枚举完成（未枚举/拔线时不能调 CDC_Transmit_FS）。 */
static uint8_t ec11_cdc_ready(void)
{
  return ((hUsbDeviceFS.pClassData != NULL) &&
          (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED)) ? 1u : 0u;
}

/* printf 重定向：syscalls.c 里的 _write() 是弱符号，这里用强符号覆盖。
 * 同一行同时写两路：
 *   - USART3：HAL 阻塞发送，保证串口助手看到的字节顺序完整；
 *   - USB CDC：非阻塞，上一包没发完就丢（日志用途，不做队列）。
 * USB 没插/没枚举时跳过 CDC，只累加计数，不影响串口。 */
int _write(int file, char *ptr, int len)
{
  (void)file;

  if ((ptr == NULL) || (len <= 0))
  {
    return 0;
  }

  if (HAL_UART_Transmit(&huart3, (uint8_t *)ptr, (uint16_t)len, 100u) == HAL_OK)
  {
    ec11_diag.tx_bytes += (uint32_t)len;
  }

  if (ec11_cdc_ready() != 0u)
  {
    if (CDC_Transmit_FS((uint8_t *)ptr, (uint16_t)len) == USBD_OK)
    {
      ec11_diag.cdc_tx_bytes += (uint32_t)len;
    }
    else
    {
      ec11_diag.cdc_tx_busy++;
    }
  }
  else
  {
    ec11_diag.cdc_tx_busy++;
  }

  return len;
}

/* USB CDC 收到数据（USB 中断上下文）：只统计 + 入环形缓冲。
 * 回发放到主循环里做（ec11_cdc_poll_echo），避免在中断里和 printf 抢 CDC。 */
void ec11_demo_cdc_rx(const uint8_t *buf, uint32_t len)
{
  uint32_t i;

  ec11_diag.cdc_rx_bytes += len;

  for (i = 0; i < len; i++)
  {
    uint16_t next = (uint16_t)((s_cdc_head + 1u) % EC11_CDC_RX_RING);

    if (next == s_cdc_tail)
    {
      ec11_diag.cdc_rx_dropped++;
      break;
    }
    s_cdc_ring[s_cdc_head] = buf[i];
    s_cdc_head = next;
  }
}

/* 把 USB 收到的数据原样回发（主循环调用，非阻塞）。
 * CDC 上一包没发完就留着下次再试；成功回发后打一行 [USB] 方便在串口侧确认。 */
static void ec11_cdc_poll_echo(void)
{
  static uint8_t echo[32];
  uint16_t n;
  uint16_t i;

  if (s_cdc_head == s_cdc_tail)
  {
    return;
  }

  if (ec11_cdc_ready() == 0u)
  {
    return;   /* USB 掉线时先留着，重新枚举后再回发 */
  }

  n = (uint16_t)((s_cdc_head + EC11_CDC_RX_RING - s_cdc_tail) % EC11_CDC_RX_RING);
  if (n > sizeof(echo))
  {
    n = (uint16_t)sizeof(echo);
  }

  for (i = 0; i < n; i++)
  {
    echo[i] = s_cdc_ring[(s_cdc_tail + i) % EC11_CDC_RX_RING];
  }

  if (CDC_Transmit_FS(echo, n) != USBD_OK)
  {
    ec11_diag.cdc_tx_busy++;
    return;   /* 保留数据，下次再试 */
  }

  s_cdc_tail = (uint16_t)((s_cdc_tail + n) % EC11_CDC_RX_RING);
  EC11_PRINTF("[USB] rx=%lu total=%lu\r\n",
         (unsigned long)n, (unsigned long)ec11_diag.cdc_rx_bytes);
}

/* 编码器 A/B 没有外部上拉：把 6 个输入脚改成内部上拉。
 * 只改上拉配置，输入模式不动；引脚分配仍以 .ioc 为准。
 * 按钮有外部上拉，这里不碰按钮脚。 */
static void ec11_encoder_inputs_pullup(void)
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

/* 读按钮原始电平并换算成“是否按下”。外部上拉 + 按钮接地 → 低电平按下。 */
static uint8_t ec11_button_pressed(const ec11_button_t *btn)
{
  return (HAL_GPIO_ReadPin(btn->port, btn->pin) == GPIO_PIN_RESET) ? 1u : 0u;
}

static void ec11_print_banner(void)
{
  EC11_PRINTF("\r\n[BOOT] EC11 demo: 3 encoders + 3 encoder buttons + 3 plain buttons (PB12/13/14)\r\n");
  EC11_PRINTF("[BOOT] E1=TIM3(PB4/PB5) B1=PB7 | E2=TIM2(PA15/PB3) B2=PB6 | E3=TIM1(PA8/PA9) B3=PA10\r\n");
  EC11_PRINTF("[BOOT] B4=PB12 B5=PB13 B6=PB14 (plain buttons, external pull-up)\r\n");
  EC11_PRINTF("[BOOT] enc pull-up=internal, TIM encoder mode TI1; buttons pull-up=external, active low\r\n");
  EC11_PRINTF("[BOOT] scan=5ms debounce=3 samples (light filter); heartbeat=1000ms; USB CDC echoes RX\r\n");
}

void ec11_demo_init(void)
{
  uint32_t i;

  memset((void *)&ec11_diag, 0, sizeof(ec11_diag));
  ec11_diag.magic = 0x31434345u;   /* "ECC1" */

  ec11_encoder_inputs_pullup();

  for (i = 0; i < EC11_CH_COUNT; i++)
  {
    ec11_encoder_t *enc = &s_enc[i];

    if (HAL_TIM_Encoder_Start(enc->htim, TIM_CHANNEL_ALL) != HAL_OK)
    {
      EC11_PRINTF("[ERR] %s encoder start failed\r\n", enc->enc_name);
    }
    __HAL_TIM_SET_COUNTER(enc->htim, 0u);
    s_last_raw[i] = (uint16_t)__HAL_TIM_GET_COUNTER(enc->htim);
    s_total[i]    = 0;
    ec11_diag.enc_raw[i]   = s_last_raw[i];
    ec11_diag.enc_total[i] = 0;
  }

  /* 上电时按住的按钮只记为初始状态，不产生按下事件 */
  for (i = 0; i < EC11_BTN_COUNT; i++)
  {
    s_btn_stable[i]          = ec11_button_pressed(&s_btn[i]);
    s_btn_samples[i]         = 0;
    ec11_diag.btn_pressed[i] = s_btn_stable[i];
  }

  ec11_print_banner();

  s_last_scan_tick      = HAL_GetTick();
  s_last_heartbeat_tick = s_last_scan_tick;
}

void ec11_demo_poll(void)
{
  uint32_t now = HAL_GetTick();
  uint32_t i;

  /* USB 回环：把电脑发来的数据原样发回，验证 PC → MCU 方向 */
  ec11_cdc_poll_echo();

  /* 5 ms 扫一次；主循环其它事情再慢也只影响采样率，不会漏读计数器（硬件计数）。 */
  if ((now - s_last_scan_tick) < EC11_SCAN_PERIOD_MS)
  {
    return;
  }
  s_last_scan_tick = now;
  ec11_diag.loop_count++;

  /* --- 编码器：16 位计数器按有符号差值展开，避免回绕出错 --- */
  for (i = 0; i < EC11_CH_COUNT; i++)
  {
    ec11_encoder_t *enc = &s_enc[i];
    uint16_t raw = (uint16_t)__HAL_TIM_GET_COUNTER(enc->htim);
    int16_t  delta = (int16_t)(raw - s_last_raw[i]);
    s_last_raw[i] = raw;
    ec11_diag.enc_raw[i] = raw;

    if (delta != 0)
    {
      s_total[i] += delta;
      ec11_diag.enc_total[i] = s_total[i];
      EC11_PRINTF("[%s] d=%+d cnt=%ld raw=%u\r\n",
             enc->enc_name, (int)delta, (long)s_total[i], (unsigned)raw);
    }
  }

  /* --- 按钮：轻量软件滤波，连续 3 次采样（约 15 ms）与稳定状态不同才认 --- */
  for (i = 0; i < EC11_BTN_COUNT; i++)
  {
    uint8_t pressed = ec11_button_pressed(&s_btn[i]);

    if (pressed != s_btn_stable[i])
    {
      s_btn_samples[i]++;
      if (s_btn_samples[i] >= EC11_DEBOUNCE_SAMPLES)
      {
        s_btn_stable[i]  = pressed;
        s_btn_samples[i] = 0;
        ec11_diag.btn_pressed[i] = pressed;
        EC11_PRINTF("[%s] %s\r\n", s_btn[i].name, pressed ? "DOWN" : "UP");
      }
    }
    else
    {
      s_btn_samples[i] = 0;
    }
  }

  /* --- 1 s 心跳：即使没人操作也能确认串口是通的 --- */
  if ((now - s_last_heartbeat_tick) >= EC11_HEARTBEAT_MS)
  {
    s_last_heartbeat_tick = now;
    EC11_PRINTF("[STAT] t=%lums E1=%ld E2=%ld E3=%ld | B1=%s B2=%s B3=%s B4=%s B5=%s B6=%s\r\n",
           (unsigned long)now,
           (long)s_total[0], (long)s_total[1], (long)s_total[2],
           s_btn_stable[0] ? "DOWN" : "UP",
           s_btn_stable[1] ? "DOWN" : "UP",
           s_btn_stable[2] ? "DOWN" : "UP",
           s_btn_stable[3] ? "DOWN" : "UP",
           s_btn_stable[4] ? "DOWN" : "UP",
           s_btn_stable[5] ? "DOWN" : "UP");
  }
}
