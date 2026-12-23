/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    perf_link.h
  * @brief   PC → MCU 性能数据 USB CDC 串口链路（8 个整数的文本帧）。
  *
  * 帧格式（ASCII 一行，PC 端由 K87SPanel 每秒发一次）：
  *
  *     $CT,CU,GT,GU,MU,VU,CP,GP\n
  *
  *   CT  CPU 温度（°C，0..999，整数）
  *   CU  CPU 占用（%，0..100）
  *   GT  GPU 温度（°C，0..999）
  *   GU  GPU 占用（%，0..100）
  *   MU  内存占用（%）
  *   VU  显存占用（%）
  *   CP  CPU 封装功耗（W，0..999）
  *   GP  GPU 功耗（W，0..999）
  *
  * 例：$54,15,38,0,62,3,19,1\n
  *
  * 2026-11-18：功耗两个字段追加在末尾（PB12 切换"占用率/功耗"显示用）；
  * 只认 8 字段的完整帧，旧 6 字段帧会被当作坏帧（frames_bad++），面板 5 s 后显示 "----"。
  *
  *
  * 解析在 main 循环里做（USB 中断只把字节塞进环形缓冲）；坏帧只计数不更新显示。
  * 超过 PERF_STALE_MS 没收到有效帧，面板改显示 "----"（见 panel_demo.c）。
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __PERF_LINK_H
#define __PERF_LINK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* SWD 诊断块：串口/USB 不通时用 ST-Link 直接读（字段小端）。
 *   arm-none-eabi-nm Debug/测试.elf | grep perf_state */
typedef struct
{
  uint32_t magic;         /* 0x50455246，字节 'P' 'E' 'R' 'F' */
  uint32_t valid;         /* 1 = 至少收到过一帧有效数据 */
  uint32_t cpu_temp;      /* °C 0..999 */
  uint32_t cpu_load;      /* % 0..100 */
  uint32_t gpu_temp;      /* °C 0..999 */
  uint32_t gpu_load;      /* % 0..100 */
  uint32_t mem_load;      /* % 0..100 */
  uint32_t vram_load;     /* % 0..100 */
  uint32_t frames_ok;     /* 有效帧计数 */
  uint32_t frames_bad;    /* 解析失败/超范围帧计数 */
  uint32_t bytes_rx;      /* USB CDC 收到的字节数 */
  uint32_t dropped;       /* 环形缓冲满而丢掉的字节数 */
  uint32_t last_rx_tick;  /* 最近一次有效帧的 HAL_GetTick() */
  /* --- 2026-11-18 功耗扩展（追加在末尾，旧字段偏移不变，SWD 注入按旧偏移仍可用） --- */
  uint32_t cpu_power;     /* W 0..999（CPU 封装功耗） */
  uint32_t gpu_power;     /* W 0..999（GPU 功耗） */
} perf_link_state_t;

extern volatile perf_link_state_t perf_state;

/* 清零状态（上电时调用，之后面板先显示 "----"） */
void perf_link_init(void);

/* USB CDC 收到数据（USB 中断上下文）：只入环形缓冲，不做解析 */
void perf_link_cdc_rx(const uint8_t *buf, uint32_t len);

/* 主循环轮询：从环形缓冲拼行并解析，有效帧写入 perf_state */
void perf_link_poll(void);

/* 距离最近一次有效帧的毫秒数；从未收到过返回 0xFFFFFFFF */
uint32_t perf_link_age_ms(void);

#ifdef __cplusplus
}
#endif

#endif /* __PERF_LINK_H */
