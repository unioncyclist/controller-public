/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    ec11_demo.h
  * @brief   EC11 编码器 + 按钮输入演示：TIM 编码器接口读数、按钮消抖、USART3 打印。
  *
  * 硬件映射（与 `测试.ioc` 一致，见 Program/README.md）：
  *   E1 = TIM3  A=PB4  B=PB5  按钮=PB7
  *   E2 = TIM2  A=PA15 B=PB3  按钮=PB6
  *   E3 = TIM1  A=PA8  B=PA9  按钮=PA10
  *   B4 = PB12  B5 = PB13  B6 = PB14（普通按钮，没有编码器）
  *
  * 编码器 A/B 没有外部上拉（用户 2026-11-10 确认），本文件在初始化时把它们改成
  * 内部上拉；六个按钮板上有外部上拉，沿用 .ioc 生成的 NOPULL，低电平有效。
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __EC11_DEMO_H
#define __EC11_DEMO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* 编码器通道数：E1/E2/E3，顺序与上面注释一致 */
#define EC11_CH_COUNT 3u
/* 按钮总数：3 个编码器自带 + PB12/PB13/PB14 三个普通按钮 */
#define EC11_BTN_COUNT 6u

/* SWD 诊断块：串口不通时用 ST-Link 直接读 RAM，字段均为小端。
 * 符号名固定为 ec11_diag，取地址：arm-none-eabi-nm Debug/测试.elf | grep ec11_diag */
typedef struct
{
  uint32_t magic;                     /* 0x31434345，字节 'E' 'C' 'C' '1' */
  uint32_t loop_count;                /* ec11_demo_poll() 扫描轮数 */
  uint32_t tx_bytes;                  /* USART3 成功发出的字节数 */
  uint32_t cdc_tx_bytes;              /* USB CDC 成功发出的字节数 */
  uint32_t cdc_tx_busy;               /* USB CDC 忙/失败而丢掉的次数 */
  uint32_t cdc_rx_bytes;              /* USB CDC 从电脑收到的字节数 */
  uint32_t cdc_rx_dropped;            /* 回环缓冲满而丢掉的字节数 */
  int32_t  enc_total[EC11_CH_COUNT];  /* 编码器累计计数（16 位计数器按有符号展开） */
  uint16_t enc_raw[EC11_CH_COUNT];    /* 最近一次读到的 TIM 计数器原值 */
  uint8_t  btn_pressed[EC11_BTN_COUNT];/* 1 = 按下（外部上拉，低有效）：B1..B6 */
} ec11_demo_diag_t;

extern volatile ec11_demo_diag_t ec11_diag;

/* 初始化：打开编码器输入上拉、启动三个 TIM 编码器、打印启动横幅。 */
void ec11_demo_init(void);

/* 主循环轮询：5 ms 扫一次编码器计数和按钮电平，有变化就打印。 */
void ec11_demo_poll(void);

/* USB CDC 收到一包数据（在 USB 中断里被 usbd_cdc_if.c 调用）：
 * 统计字节数并把数据原样回发，用来验证 PC → MCU 方向。 */
void ec11_demo_cdc_rx(const uint8_t *buf, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* __EC11_DEMO_H */
