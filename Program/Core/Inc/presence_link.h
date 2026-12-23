/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    presence_link.h
  * @brief   HLK-LD2410D 人在传感器 OUT → PB1 的 GPIO 逻辑输入读取与串口打印。
  *
  * 本模块只读电平（高 = 有人 / 低 = 无人，按规格书 §3.2），不发 UART 命令、
  * 不改传感器配置，也不做人在状态机和灯光策略；本轮只验证 PB1 能不能读到
  * 传感器 OUT 的 0/1 翻转。
  *
  * 硬件注意：PB1 在 .ioc 里的标签是 LD2410_OUT（GPIO_Input），本轮由本模块
  * 在 USER CODE 里重新初始化成输入 + 内部下拉，这样传感器没上电/线松时读到
  * 0（无人），不会悬空乱跳。
  ******************************************************************************
  */
/* USER CODE END Header */
#ifndef PRESENCE_LINK_H
#define PRESENCE_LINK_H

#include <stdint.h>

/* 采样与打印参数：改这里就够，presence_link.c 里没有别的硬编码周期 */
#define PRESENCE_SAMPLE_MS   10u    /* GPIO 采样周期 */
#define PRESENCE_DEBOUNCE_N  3u     /* 连续 3 次与稳定值不同才翻转，≈30 ms */
#define PRESENCE_PRINT_MS    1000u  /* 状态心跳打印周期 */

void presence_link_init(void);
void presence_link_poll(void);

/* 消抖后的人在场电平：1 = 有人（OUT 高），0 = 无人（OUT 低/传感器没上电）。
 * 返回的是"上一次 presence_link_poll() 消抖后的值"（30 ms 内翻转才更新），
 * 所以主循环里应该先 presence_link_poll() 再 control_ui_poll()。
 * 本模块只给状态，不做延时/失联策略——那是 control_ui（语义层）的事。 */
uint8_t presence_link_level(void);

#endif /* PRESENCE_LINK_H */
