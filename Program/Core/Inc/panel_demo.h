/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    panel_demo.h
  * @brief   数码管性能监测显示：两块 TM1680 面板显示 CPU/GPU/内存指标，
  *          PB12 切换"占用率 / 功耗"两种数据类型（中间 2 s 预览标签）。
  *
  * 每行 4 位 = 2 个两位小单元，格式为"3 位数值右对齐 + 单位"：
  *
  *   模块 0（0xE4）:  行1 CPU 占用%/功耗 W   行2 GPU 占用%/功耗 W   行3 显存占用 %
  *   模块 1（0xE5）:  行1 CPU 温度 C         行2 GPU 温度 C         行3 内存占用 %
  *
  * 数据类型（PB12 = B4，按一下切换一次）：
  *   模式 0 "占用率"：模块 0 行1/2 = CPU/GPU 占用（%）
  *   模式 1 "功耗"  ：模块 0 行1/2 = CPU/GPU 功耗（W）
  * 每次切换前，6 个格子一次显示 2 s "将要显示的数据类型"标签（4 位以内、全大写）：
  *   CPU 温度=CPU、GPU 温度=GPU、CPU 占用=ULT%、GPU 占用=ULT%、
  *   CPU 功耗=POW、GPU 功耗=POW、显存=VRAM、内存=RAM。
  *
  * 数据由 perf_link 提供（USB CDC，PC 端发 `$CT,CU,GT,GU,MU,VU,CP,GP\n`）；上电先
  * 全 8 自检 300 ms，之后没数据 / 断流超过 5 s 时每行显示 "----"。
  *
  * 面板由 TM1680 驱动（软 I2C：SCL=PA4 / SDA=PA5），亮度默认 PWM 5/16
  * （16 档里的 31.25%，最接近"最大亮度 1/3"；3V3 由 USB 5V 降压电路提供）。
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __PANEL_DEMO_H
#define __PANEL_DEMO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* 面板位数：3 行 x 4 位 */
#define PANEL_DIGIT_COUNT 12u

/* SWD 诊断块：串口/USB 都不通时用 ST-Link 直接读 RAM（小端）。
 * 取地址：arm-none-eabi-nm Debug/测试.elf | grep panel_diag */
typedef struct
{
  uint32_t magic;                        /* 0x50534C50，字节 'P' 'L' 'S' 'P' */
  uint32_t present;                      /* 1 = 已探测到面板并初始化成功 */
  uint32_t dev_count;                    /* 探测到的 TM1680 颗数 */
  uint32_t probe_tries;                  /* 探测/初始化尝试次数 */
  int32_t  last_err;                     /* 最近一次错误码（0 = 正常，-6 = SDA 被拉住） */
  uint32_t flush_count;                  /* 整帧下发次数 */
  uint32_t retry_count;                  /* 面板掉线后的重试次数 */
  uint32_t health_count;                 /* 周期健康检查次数（每 5 s 一次） */
  uint32_t recover_count;                /* I2C 总线解锁（SDA 被拉住）次数 */
  /* --- 2026-11-18 显示数据类型切换（PB12） --- */
  uint32_t data_mode;                    /* 0 = 占用率（%），1 = 功耗（W） */
  uint32_t preview_active;               /* 1 = 正在显示"将要显示的数据类型"标签 */
  uint32_t preview_count;                /* 进入预览的次数（= 有效切换请求数） */
  uint32_t mode_switch_count;            /* 预览结束、真正切换数据类型的次数 */
  /* --- 2026-11-19 旋钮/按钮叠加显示 + 运行期亮度（control_ui 驱动） --- */
  uint32_t duty;                         /* 当前 PWM 档 0..15（panel_configure 用这个值） */
  uint32_t overlay_active;               /* 1 = 至少显示过一次瞬时叠加 */
  uint32_t ui_show_count;                /* panel_demo_show() 调用次数 */
  uint32_t sticky_vram;                  /* 1 = 显存行常驻 MUTE */
  uint32_t sticky_ram;                   /* 1 = 内存行常驻 MUTE */
  /* --- 2026-11-25 息屏 + 状态小数点（control_ui 驱动，追加在末尾，旧偏移不变） --- */
  uint32_t screen_off;                   /* 1 = 整屏息屏（全空白帧，只留 dp_mask 指定行的 DP） */
  uint32_t dp_mask;                      /* PANEL_DP_* 位或：哪些行的最右位点亮小数点 */
} panel_demo_diag_t;

/* 叠加显示行编号：与 control_ui.h 的 UI_ROW_* 一致（这里是底层定义的源头） */
#define PANEL_ROW_VRAM  0u   /* 模块 0 第 3 行 = 单元 05 06（物理右下）：显存 % */
#define PANEL_ROW_RAM   1u   /* 模块 1 第 3 行 = 单元 11 12（物理左下）：内存 % */

extern volatile panel_demo_diag_t panel_diag;

/* 探测 + 初始化面板（含一次全 8 自检），并先显示 "----"。失败时 poll 里定时重试。 */
void panel_demo_init(void);

/* 主循环轮询：处理 PB12 切换（含 2 s 标签预览）；面板不在线就每 2 s 重试；
 * 每 1 s 按 perf_state 重建画面（有叠加/闪烁/预览时 100 ms）；每 5 s 健康检查、
 * 每 10 s 打一行状态。B4 的按下沿由 control_ui 转交 panel_demo_toggle_data_type()。 */
void panel_demo_poll(void);

/* ---- 叠加显示（行优先级：瞬时槽 > 常驻槽 > 性能数值；B4 预览期间让位） ---- */
/* 在指定行弹 4 位文本 ms 毫秒；blink != 0 时 250 ms 亮/灭交替。 */
void panel_demo_show(uint8_t row, const char *text4, uint16_t ms, uint8_t blink);
/* 设置/清除常驻文本（静音 MUTE）；text4 = NULL 表示清除。 */
void panel_demo_set_sticky(uint8_t row, const char *text4);
/* 立刻清掉该行的瞬时槽（还没到期也清），让常驻槽/性能数值马上露出来。
 * 用途：刚转过旋钮（瞬时有内容）就按下静音键，MUTE 要立刻可见。 */
void panel_demo_clear_transient(uint8_t row);

/* ---- 息屏 / 状态小数点（2026-11-25，control_ui 驱动） ----
 * 息屏不是发 LED_OFF：5 s 健康检查会重发 LED_ON 把屏点亮。这里用"12 位全空白帧"
 * （空格字形 mask=0）实现，并且照常每帧补 DP，所以健康检查/掉线重连后回到的仍是
 * 息屏画面，只有 dp_mask 指定的几位小数点亮着。
 *
 * DP 位置 = 该行第 4 个字符（物理最右的单位格）。注意两块面板物理位置对调后
 * （2026-11-25 重新接线，见 panel_demo.c 的 panel_apply_labels）：
 *   dev0 显示温度/内存帧、dev1 显示占用/功耗帧，于是：
 *   PANEL_DP_CPU_TEMP  dev1 行1（CPU 占用/功耗） COM3
 *   PANEL_DP_GPU_TEMP  dev1 行2（GPU 占用/功耗） COM11
 *   PANEL_DP_VRAM      dev1 行3（显存行，历史名） COM7 */
#define PANEL_DP_CPU_TEMP  0x01u  /* dev1 行1（CPU 占用/功耗）最右位的小数点 */
#define PANEL_DP_GPU_TEMP  0x02u  /* dev1 行2（GPU 占用/功耗）最右位的小数点 */
#define PANEL_DP_VRAM      0x04u  /* dev1 行3（显存行，历史名 VRAM）最右位的小数点 */

/* 设置息屏状态与状态小数点：
 *   off = 1 → 12 位全部空白，只保留 dp_mask 指定行的 DP；
 *   off = 0 → 正常性能/叠加显示，但 dp_mask 的 DP 仍然点亮（"非自动"常亮指示）。
 * 只存状态并置刷新标志，实际软 I2C 在下一轮 panel_demo_poll() 里下发（<= 100 ms 生效）；
 * 状态没变化时直接返回，不打断当前画面。息屏期间叠加槽/预览/数据类型状态全部保留。 */
void    panel_demo_set_screen(uint8_t off, uint8_t dp_mask);
uint8_t panel_demo_screen_off(void);   /* 1 = 当前整屏息屏 */
uint8_t panel_demo_dp_mask(void);      /* 当前 PANEL_DP_* 位或 */

/* ---- 运行期亮度（TM1680 PWM） ---- */
/* 设置亮度档 0..15（0 = 1/16，15 = 16/16）。面板不在线时只存值，
 * 重连后由 panel_configure() 带出去；健康检查不会把它打回默认值。 */
void    panel_demo_set_duty(uint8_t level);
uint8_t panel_demo_duty(void);

/* B4（PB12）按下：2 s 标签预览后切换"占用率 ⇄ 功耗"。 */
void panel_demo_toggle_data_type(void);

#ifdef __cplusplus
}
#endif

#endif /* __PANEL_DEMO_H */
