/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    panel_demo.c
  * @brief   数码管性能监测显示：两块 TM1680 面板按 host 串口帧显示 CPU/GPU/内存指标。
  *
  * 画面布局（4 位/行 = 2 个两位小单元；每行"3 位数值右对齐 + 单位"）：
  *   模块 0（0xE4）:  行1 CPU 占用%/功耗 W   行2 GPU 占用%/功耗 W   行3 显存占用 %
  *   模块 1（0xE5）:  行1 CPU 温度 C         行2 GPU 温度 C         行3 内存占用 %
  * 数据来自 perf_link（USB CDC 收到的 `$CT,CU,GT,GU,MU,VU,CP,GP\n` 帧）；
  * 超时没数据/从没收到数据时每行显示 "----"。
  *
  * 显示数据类型（2026-11-18 起，2026-11-19 改标签）：PB12（B4）按一下切换一次
  *   - 模式 0：模块 0 行1/2 显示 CPU/GPU 占用率（%）
  *   - 模式 1：模块 0 行1/2 显示 CPU/GPU 功耗（W）
  * 切换前先预览 2 s：6 个格子一次显示"将要显示的数据类型"，每格 4 位以内、全大写：
  *   CPU 温度=CPU、GPU 温度=GPU、CPU 占用=ULT%、GPU 占用=ULT%、
  *   CPU 功耗=POW、GPU 功耗=POW、显存=VRAM、内存=RAM；2 s 后换成数值。
  * 再按一下用同样方式切回。
  *
  * 刷新策略：
  *   - 上电自检全 8 后先显示 "----"；
  *   - 主循环每 PANEL_REFRESH_MS 从 perf_state 重建两帧并下发（1 Hz 数据）；
  *   - 预览是单帧标签，显示满 2 s 后立即切到目标数据类型；
  *   - 每 5 s 健康检查仍按各自帧重写，掉线自动重试。
  *
  * 旋钮/按钮的叠加显示（2026-11-19，control_ui 驱动）：
  *   - 两行可被临时占用：显存行（模块 0 第 3 行 = 单元 05 06）与内存行（模块 1 第 3 行
  *     = 单元 11 12）；每行一个"瞬时槽"（2 s，可闪烁）加一个"常驻槽"（静音 MUTE）；
  *   - 行优先级：瞬时值 > 常驻 MUTE > 性能数值；B4 预览期间 6 行全部标签，叠加显示让位；
  *   - 有叠加/闪烁/预览时刷新周期从 1 s 提到 100 ms（一次全量约 8.6 ms 软 I2C）。
  *
  * 息屏 / 状态小数点（2026-11-25，control_ui 驱动）：
 *   - panel_demo_set_screen(off, dp_mask)：off=1 时 6 行全空白（12 个空格字符 + 整帧下发），
 *     只保留 dp_mask 指定的三行"最右位"小数点（DP）；off=0 回到性能/叠加显示，DP 仍亮；
 *   - 不用 LED_OFF 造息屏：5 s 健康检查会重发 LED_ON，屏会自己亮回来；空白帧每帧重画，
 *     健康检查/掉线重连后回到的仍是息屏画面（重连时跳过全 8 自检）；
 *   - 息屏期间叠加槽/常驻槽/预览/数据类型状态全部保留，恢复亮屏后立即可见。
 *
 * 亮度：本文件持有运行期亮度档 s_duty，panel_configure() 用它而不是编译期默认值，
  * 否则每 5 s 的健康检查会把旋钮调好的亮度打回 TM1680_PWM_DEFAULT。
  *
  * 面板不在线（没接、没共地、降压没起来）不会卡住主循环：
  * 初始化失败后每 PANEL_RETRY_MS 重试一次，期间 ADC 等其它功能照常。
  ******************************************************************************
  */
/* USER CODE END Header */

#include "panel_demo.h"
#include "tm1680.h"
#include "perf_link.h"
#include "adc_demo.h"
#include "main.h"

#include <stdio.h>
#include <string.h>
/* 串口打印闸门：g_serial_only_adc=1 时面板横幅/状态/错误行全部静默，
 * 只保留 adc_demo 的 [A0] 行（调试 A0 用）。 */
#define PANEL_PRINTF(...) do { if (g_serial_only_adc == 0u) { printf(__VA_ARGS__); } } while (0)


/* 探测到 2 颗（含）以上时，是否按 tm1680 分支验证过的级联接法配置：
 *   从机 0xE5 → SLAVE MODE(0x90)，主机 0xE4 → RC Master Mode1(0x9A)，
 *   前提是两颗的 OSC/SYNC 相连。
 * 如果你的两颗模块是各自独立时钟（OSC/SYNC 不相连），把这里改成 0。 */
#ifndef PANEL_ASSUME_CASCADE
#define PANEL_ASSUME_CASCADE 1
#endif

#define PANEL_RETRY_MS     2000u    /* 面板不在线时的重试周期 */
#define PANEL_SELFTEST_MS   300u    /* 全 8 自检停留时间 */
#define PANEL_HEALTH_MS    5000u    /* 周期健康检查：总线解锁 + 重新探测 + 配置刷新 */
#define PANEL_STATUS_MS   10000u    /* 每 10 s 打一行面板状态，USB 串口单独就能看 */
#define PANEL_REFRESH_MS   1000u    /* 从 perf_state 重建画面的周期（host 1 Hz 发数据） */
#define PANEL_STALE_MS     5000u    /* 超过这么久没收到有效帧就显示 "----" */
#define PANEL_PREVIEW_MS   2000u    /* 切换数据类型前的标签预览总时长（单帧标签，一次显示完） */
#define PANEL_UI_REFRESH_MS  100u   /* 有瞬时叠加/闪烁/预览时的刷新周期（平时 1 s） */
#define PANEL_BLINK_MS       250u   /* 闪烁的半周期（设备不可切换时名字闪动） */
#define PANEL_UI_ROWS         2u    /* 可被叠加显示占用的行数：显存行 + 内存行 */
/* 上电初始亮度档：5/16（沿用已验证的亮度）。control_ui 上电后会读 panel_demo_duty()
 * 作为自己的起始档，自动亮度接管前保持这个值。 */
#define PANEL_DUTY_BOOT       5u

/* 物理位置（0 = 左上，行优先） → TM1680 COM 号。
 * 3 行 x 4 位面板的位序由 tm1680 分支 §5 实机确认：
 *   行1: COM0..3   行2: COM8..11   行3: COM4..7 */
static const uint8_t s_pos_com[PANEL_DIGIT_COUNT] =
{
  0u, 1u, 2u, 3u,
  8u, 9u, 10u, 11u,
  4u, 5u, 6u, 7u,
};

/* 显示布局：每行 4 位 = 2 个两位小单元，格式"3 位十进制右对齐 + 单位"。
 *   模式 0（占用率）  模块 0（0xE4）  行1: CPU 占用 %  行2: GPU 占用 %  行3: 显存占用 %
 *   模式 1（功耗）    模块 0（0xE4）  行1: CPU 功耗 W  行2: GPU 功耗 W  行3: 显存占用 %
 *   两种模式共用      模块 1（0xE5）  行1: CPU 温度 C  行2: GPU 温度 C  行3: 内存占用 %
 * 数值 <100 时高位补空白（例如 " 54C" / "  5%" / " 19W"），100..999 显示 3 位。 */

volatile panel_demo_diag_t panel_diag;

static uint8_t  s_present;                              /* 面板已初始化成功 */
static uint32_t s_next_retry_tick;                      /* 下次尝试探测的时刻 */
static uint32_t s_last_health_tick;                     /* 上次健康检查时刻 */
static uint32_t s_last_status_tick;                     /* 上次打印面板状态时刻 */
static uint32_t s_last_refresh_tick;                    /* 上次按 perf_state 重建画面的时刻 */
static char     s_frame[2][PANEL_DIGIT_COUNT];          /* 模块 0/1 各自的 12 字符帧 */

/* 显示数据类型切换（PB12 / B4）的状态机：
 *   s_data_mode      当前正在显示的数据类型：0 = 占用率（%），1 = 功耗（W）
 *   s_preview        1 = 正在显示"将要显示的数据类型"标签（2 s）
 *   s_preview_target 预览结束后要切到的数据类型
 *   s_preview_tick   预览开始时刻 */
static uint8_t  s_data_mode;
static uint8_t  s_preview;
static uint8_t  s_preview_target;
static uint32_t s_preview_tick;

/* 运行期亮度档（0..15 -> PWM 1/16..16/16）。panel_configure() 用这个值，
 * 不再用编译期 TM1680_PWM_DEFAULT，否则每 5 s 健康检查会把亮度打回去。 */
static uint8_t  s_duty;

/* 叠加显示槽（control_ui 通过 panel_demo_show()/panel_demo_set_sticky() 写入）：
 *   s_overlay[i]  瞬时槽：文本 4 位 + 到期 tick + 是否闪烁（i = 0 显存行 / 1 内存行）
 *   s_sticky[i]   常驻槽：静音时的 "MUTE"，空串 = 无常驻内容
 * 行优先级：瞬时 > 常驻 > 性能数值；B4 预览期间两者都让位（6 行全标签）。 */
typedef struct
{
  char     text[5];
  uint32_t until;
  uint8_t  active;
  uint8_t  blink;
} panel_overlay_t;

static panel_overlay_t s_overlay[PANEL_UI_ROWS];
static char            s_sticky[PANEL_UI_ROWS][5];
static uint8_t         s_force_refresh;   /* 1 = 下一轮 poll 立刻重画 */

/* 息屏 / 状态小数点（2026-11-25，control_ui 调用 panel_demo_set_screen()）：
 *   s_screen_off  1 = 整屏息屏：6 行全部写空格（字形 mask=0），只保留 s_dp_mask 的 DP；
 *                 叠加槽/常驻槽/预览/数据类型的状态都照常保留，恢复亮屏后原样回来；
 *   s_dp_mask     PANEL_DP_* 位或：哪些行"第 4 个字符（物理最右单位格）"的 DP 要点亮；
 *                 因为 set_char 会清该位 DP，所以由 panel_write_frame() 在写完 12 个
 *                 字符之后、整帧下发之前补，每帧都补（探针/重连会清帧缓存）。 */
static uint8_t         s_screen_off;
static uint8_t         s_dp_mask;

/* ------------------------------ 面板配置 ---------------------------------- */
/* 单颗/多颗统一流程，按规格书推荐的顺序：
 *   (SYS DIS) → COM Option → PWM → (级联模式) → SYS EN → (清显存) → LED ON
 *
 * full_reset = 1：整机初始化，会 SYS DIS 并清空显存（开机 / 设备数变化时用）；
 * full_reset = 0：健康检查用的幂等刷新，不发 SYS DIS、不清显存，不会闪屏，
 *                 用来把"单独掉电/复位后停在 SYS DIS"的 TM1680 拉回来。 */
static int panel_configure(uint8_t full_reset)
{
  uint8_t n = tm1680_count();
  uint8_t i;
  int ret;
  int first = TM1680_OK;

  if (n == 0u)
  {
    return TM1680_ERR_NO_DEVICE;
  }

  /* 1) 整机初始化时先让所有芯片停下来（LED 循环关） */
  if (full_reset != 0u)
  {
    for (i = 0u; i < n; i++)
    {
      ret = tm1680_cmd_at(i, TM1680_CMD_SYS_DIS);
      if ((ret != TM1680_OK) && (first == TM1680_OK))
      {
        first = ret;
      }
    }
  }

  /* 2) COM Option + PWM（亮度最低档），即使芯片刚掉电复位也会重新生效 */
  for (i = 0u; i < n; i++)
  {
    ret = tm1680_cmd_at(i, TM1680_CMD_COM_16COM_NMOS);
    if (ret == TM1680_OK)
    {
      /* 用运行期亮度档（旋钮/自动亮度改过的值），不用编译期默认值 */
      ret = tm1680_set_duty_at(i, s_duty);
    }
    if ((ret != TM1680_OK) && (first == TM1680_OK))
    {
      first = ret;
    }
  }

  /* 3) 两颗以上：按 tm1680 分支的级联接法配置，先给从机再给主机 */
#if (PANEL_ASSUME_CASCADE != 0)
  if (n > 1u)
  {
    for (i = 1u; i < n; i++)
    {
      ret = tm1680_cmd_at(i, TM1680_CMD_SLAVE);
      if ((ret != TM1680_OK) && (first == TM1680_OK))
      {
        first = ret;
      }
    }
    ret = tm1680_cmd_at(0u, TM1680_CMD_RC_MASTER_MODE1);
    if ((ret != TM1680_OK) && (first == TM1680_OK))
    {
      first = ret;
    }
  }
#endif

  /* 4) 开振荡器；(整机初始化时)清显存；开 LED 循环 */
  for (i = 0u; i < n; i++)
  {
    ret = tm1680_cmd_at(i, TM1680_CMD_SYS_EN);
    if ((ret == TM1680_OK) && (full_reset != 0u))
    {
      ret = tm1680_clear_at(i);
    }
    if ((ret == TM1680_OK) && (full_reset != 0u))
    {
      ret = tm1680_flush_at(i);
    }
    if (ret == TM1680_OK)
    {
      ret = tm1680_cmd_at(i, TM1680_CMD_LED_ON);
    }
    if ((ret != TM1680_OK) && (first == TM1680_OK))
    {
      first = ret;
    }
  }

  return first;
}

/* 把一帧 12 字符写到指定的一个面板并整帧下发 */
static int panel_write_frame(uint8_t dev, const char *chars)
{
  uint8_t p;

  for (p = 0u; p < PANEL_DIGIT_COUNT; p++)
  {
    (void)tm1680_set_char_at(dev, s_pos_com[p], chars[p]);
  }

  /* 状态小数点（2026-11-25）：tm1680_set_char_at() 会把该位的 DP 清掉（字形表里
   * 没有一项含 ROW_DP），所以必须在 12 个字符之后、整帧下发之前补；
   * 而且要每帧都补——probe 会清 s_dev 帧缓存，健康检查/重连都会重建这一帧。
   * 两块面板内容对调后（见 panel_apply_labels），三个指示点都在 dev1：
   *   PANEL_DP_CPU_TEMP dev1 行1 = 字符位 3  → COM3  （占用/功耗组 CPU 行）
   *   PANEL_DP_GPU_TEMP dev1 行2 = 字符位 7  → COM11 （占用/功耗组 GPU 行）
   *   PANEL_DP_VRAM     dev1 行3 = 字符位 11 → COM7  （显存行，用户 2026-11-25 指定） */
  if ((dev == 1u) && ((s_dp_mask & PANEL_DP_CPU_TEMP) != 0u))
  {
    (void)tm1680_set_pixel_at(dev, s_pos_com[3], TM1680_ROW_DP, 1u);
  }
  if ((dev == 1u) && ((s_dp_mask & PANEL_DP_GPU_TEMP) != 0u))
  {
    (void)tm1680_set_pixel_at(dev, s_pos_com[7], TM1680_ROW_DP, 1u);
  }
  if ((dev == 1u) && ((s_dp_mask & PANEL_DP_VRAM) != 0u))
  {
    (void)tm1680_set_pixel_at(dev, s_pos_com[11], TM1680_ROW_DP, 1u);
  }

  return tm1680_flush_at(dev);
}

/* 所有面板显示同一帧（自检用） */
static int panel_apply_all(const char *chars)
{
  uint8_t n = tm1680_count();
  uint8_t i;
  int ret;
  int first = TM1680_OK;

  for (i = 0u; i < n; i++)
  {
    ret = panel_write_frame(i, chars);
    if ((ret != TM1680_OK) && (first == TM1680_OK))
    {
      first = ret;
    }
  }

  if (first == TM1680_OK)
  {
    panel_diag.flush_count++;
  }
  return first;
}

/* 每个面板写自己的帧。2026-11-25 用户重新接线后两块面板的物理位置对调，
 * 这里交换 device -> frame 的映射（不发任何硬件命令，只换内容）：
 *   dev0（0xE4）显示温度/内存帧 s_frame[1]，dev1（0xE5）显示占用/功耗帧 s_frame[0]。
 * 结果：物理左侧显示"占用/功耗"组、右侧显示"温度/内存"组；CPU/GPU 状态 DP
 * （写在 dev1 行1/行2）因此落在功耗组，第三个 DP（dev0 行3）落在内存组，
 * 与用户 2026-11-25 的指示位置要求一致。 */
static int panel_apply_labels(void)
{
  uint8_t n = tm1680_count();
  uint8_t i;
  int ret;
  int first = TM1680_OK;

  for (i = 0u; i < n; i++)
  {
    ret = panel_write_frame(i, s_frame[(i == 0u) ? 1u : 0u]);
    if ((ret != TM1680_OK) && (first == TM1680_OK))
    {
      first = ret;
    }
  }

  if (first == TM1680_OK)
  {
    panel_diag.flush_count++;
  }
  return first;
}

/* 探测 → 编程 → 全 8 自检。成功返回 1。 */
static uint8_t panel_try_start(void)
{
  uint8_t n;
  uint8_t i;
  char eight[PANEL_DIGIT_COUNT];
  int ret;

  panel_diag.probe_tries++;
  s_next_retry_tick = HAL_GetTick() + PANEL_RETRY_MS;

  n = tm1680_probe_all();
  panel_diag.dev_count = n;
  if (n == 0u)
  {
    panel_diag.last_err = tm1680_diag.err;
    if (tm1680_diag.err == TM1680_ERR_BUS)
    {
      PANEL_PRINTF("[PANEL] SDA stuck low, 9-clock recovery failed; check pull-up/3V3/GND, retry in %lums\r\n",
             (unsigned long)PANEL_RETRY_MS);
    }
    else
    {
      PANEL_PRINTF("[PANEL] no ACK on SCL=PA4/SDA=PA5 (count=0); check 3V3/GND/SCL/SDA, retry in %lums\r\n",
             (unsigned long)PANEL_RETRY_MS);
    }
    return 0u;
  }

  PANEL_PRINTF("[PANEL] probe 0xE4..0xE7 -> %u device(s):", (unsigned)n);
  for (i = 0u; i < n; i++)
  {
    PANEL_PRINTF(" 0x%02X", (unsigned)tm1680_addr(i));
  }
  PANEL_PRINTF("\r\n");

  ret = panel_configure(1u);
  panel_diag.last_err = ret;
  if (ret != TM1680_OK)
  {
    PANEL_PRINTF("[PANEL] init failed err=%d, retry in %lums\r\n", (int)ret, (unsigned long)PANEL_RETRY_MS);
    return 0u;
  }

  /* 全 8 自检：每块面板 12 位同时显示 8，肉眼确认每位、每段都能亮。
   * 息屏期间跳过自检（否则重连会亮 300 ms），直接写空白帧 + 状态 DP。 */
  for (i = 0u; i < PANEL_DIGIT_COUNT; i++)
  {
    eight[i] = (s_screen_off != 0u) ? ' ' : '8';
  }
  ret = panel_apply_all(eight);
  panel_diag.last_err = ret;
  if (ret != TM1680_OK)
  {
    PANEL_PRINTF("[PANEL] self-test flush failed err=%d, retry in %lums\r\n",
           (int)ret, (unsigned long)PANEL_RETRY_MS);
    return 0u;
  }
  if (s_screen_off != 0u)
  {
    PANEL_PRINTF("[PANEL] self-test skipped (screen off): blank frame written\r\n");
  }
  else
  {
    PANEL_PRINTF("[PANEL] self-test: 12 digits show '8' for %lums\r\n", (unsigned long)PANEL_SELFTEST_MS);
    HAL_Delay(PANEL_SELFTEST_MS);
  }

  s_present = 1u;
  panel_diag.present = 1u;
  panel_diag.last_err = TM1680_OK;
  s_last_health_tick = HAL_GetTick();
  s_last_status_tick = s_last_health_tick;
  s_last_refresh_tick = s_last_health_tick;
  PANEL_PRINTF("[PANEL] ready: pwm=5/16, M0: CPU%%/GPU%%/VRAM%% (B4 -> CPU-W/GPU-W), M1: CPU-C/GPU-C/MEM%%\r\n");
  return 1u;
}

/* ------------------------------ 显示内容 ---------------------------------- */
/* 把数值格式化成一行 4 个字符：3 位十进制右对齐（高位补空白）+ 单位。
 * stale != 0 时整行显示 "----"（还没收到数据或串口断流）。 */
static void panel_format_row(char out[4], uint32_t value, char unit, uint8_t stale)
{
  if (stale != 0u)
  {
    out[0] = '-';
    out[1] = '-';
    out[2] = '-';
    out[3] = '-';
    return;
  }

  if (value > 999u)
  {
    value = 999u;
  }

  out[0] = (value >= 100u) ? (char)('0' + (value / 100u)) : ' ';
  out[1] = (value >= 10u)  ? (char)('0' + ((value / 10u) % 10u)) : ' ';
  out[2] = (char)('0' + (value % 10u));
  out[3] = unit;
}

/* 预览标签：每个格子 4 位以内、一次显示完整（全大写），整批显示 2 s。
 * 行顺序与面板一致：M0 行1/2/3 = CPU占/GPU占/显存，M1 行1/2/3 = CPU温度/GPU温度/内存。
 * 温度、内存、显存两种模式相同；只有 CPU/GPU 两行随模式变（ULT% <-> POW）。 */
static const char s_label[2][6][5] =
{
  { "ULT%", "ULT%", "VRAM", "CPU ", "GPU ", "RAM " },   /* 模式 0：占用率 */
  { "POW ", "POW ", "VRAM", "CPU ", "GPU ", "RAM " },   /* 模式 1：功耗 */
};

static void panel_copy_row(char *dst, const char *src)
{
  uint8_t i;

  for (i = 0u; i < 4u; i++)
  {
    dst[i] = src[i];
  }
}

/* 把叠加显示盖到对应的两行上：i = 0 → rows[2]（显存行），i = 1 → rows[5]（内存行）。
 * 瞬时槽有效时优先；否则用常驻槽（静音 MUTE）；都没有就保留性能数值。
 * 闪烁只在"灭"相位把整行清空，亮相位照常显示文本。 */
static void panel_apply_overlay(char rows[6][4])
{
  uint32_t now = HAL_GetTick();
  uint8_t  i;

  for (i = 0u; i < PANEL_UI_ROWS; i++)
  {
    char   *dst    = &rows[(i == 0u) ? 2u : 5u][0];
    uint8_t active = ((s_overlay[i].active != 0u) &&
                      ((int32_t)(s_overlay[i].until - now) > 0)) ? 1u : 0u;

    if (active != 0u)
    {
      if ((s_overlay[i].blink != 0u) && (((now / PANEL_BLINK_MS) & 1u) != 0u))
      {
        panel_copy_row(dst, "    ");
      }
      else
      {
        panel_copy_row(dst, s_overlay[i].text);
      }
      continue;
    }

    if (s_sticky[i][0] != '\0')
    {
      panel_copy_row(dst, s_sticky[i]);
    }
  }
}

/* 是否有"需要快刷新"的内容：B4 预览，或任一瞬时槽（含闪烁）还没到期。
 * 常驻 MUTE 是静态文本，不需要提高刷新率。 */
static uint8_t panel_ui_busy(uint32_t now)
{
  uint8_t i;

  /* 息屏时画面恒定（6 行全空白 + 固定的状态 DP），没有任何可见变化需要 100 ms 刷新；
   * 叠加槽到期/预览切换照常在 poll 里跑并置 s_force_refresh，恢复亮屏时一次画全。
   * 这样息屏期间不会每 100 ms 白付一次 ~8.6 ms 的软 I2C。 */
  if (s_screen_off != 0u)
  {
    return 0u;
  }

  if (s_preview != 0u)
  {
    return 1u;
  }
  for (i = 0u; i < PANEL_UI_ROWS; i++)
  {
    if ((s_overlay[i].active != 0u) && ((int32_t)(s_overlay[i].until - now) > 0))
    {
      return 1u;
    }
  }
  return 0u;
}

/* 生成两块模块各自的 12 字符帧。
 * 预览中显示"将要显示的数据类型"标签；平时按 s_data_mode 显示数值（占用率或功耗）。
 * 每行的 4 个字符按物理位置连续排列，写入时再经 s_pos_com 映射到 COM。
 * 息屏（s_screen_off != 0）时 6 行一次全填空格，跳过预览/数值/叠加的渲染；
 * 只跳过渲染、不清任何槽状态，所以恢复亮屏后预览/瞬时槽/常驻槽原样回来。 */
static void panel_build(void)
{
  char rows[6][4];
  uint8_t i;

  if (s_screen_off != 0u)
  {
    for (i = 0u; i < 6u; i++)
    {
      panel_copy_row(rows[i], "    ");
    }
  }
  else if (s_preview != 0u)
  {
    for (i = 0u; i < 6u; i++)
    {
      panel_copy_row(rows[i], s_label[s_preview_target][i]);
    }
  }
  else
  {
    uint8_t stale = ((perf_state.valid == 0u) || (perf_link_age_ms() > PANEL_STALE_MS)) ? 1u : 0u;

    /* 模块 0 行1/2：占用率（%）或功耗（W），由 PB12 切换 */
    if (s_data_mode == 0u)
    {
      panel_format_row(rows[0], perf_state.cpu_load, '%', stale);
      panel_format_row(rows[1], perf_state.gpu_load, '%', stale);
    }
    else
    {
      panel_format_row(rows[0], perf_state.cpu_power, 'W', stale);
      panel_format_row(rows[1], perf_state.gpu_power, 'W', stale);
    }
    panel_format_row(rows[2], perf_state.vram_load, '%', stale);
    /* 模块 1：温度与内存占用，两种数据类型共用 */
    panel_format_row(rows[3], perf_state.cpu_temp, 'C', stale);
    panel_format_row(rows[4], perf_state.gpu_temp, 'C', stale);
    panel_format_row(rows[5], perf_state.mem_load, '%', stale);

    /* 叠加显示：平时盖在显存行/内存行上（预览期间已在上面的分支里让位） */
    panel_apply_overlay(rows);
  }

  for (i = 0u; i < 3u; i++)
  {
    panel_copy_row(&s_frame[0][4u * i], rows[i]);
    panel_copy_row(&s_frame[1][4u * i], rows[3u + i]);
  }
}

/* 重建画面并整帧下发（两块面板内容不同）。失败则退回"面板掉线"状态，由 poll 定时重试。 */
static void panel_refresh(void)
{
  int ret;

  panel_build();
  ret = panel_apply_labels();
  if (ret != TM1680_OK)
  {
    panel_diag.last_err = ret;
    panel_diag.present = 0u;
    s_present = 0u;
    s_next_retry_tick = HAL_GetTick() + PANEL_RETRY_MS;
    panel_diag.retry_count++;
    PANEL_PRINTF("[PANEL] flush failed err=%d, retry in %lums\r\n", (int)ret, (unsigned long)PANEL_RETRY_MS);
    return;
  }
  panel_diag.last_err = TM1680_OK;
}

/* ------------------------------ 周期健康检查 ------------------------------ */
/* 每 PANEL_HEALTH_MS 一次，处理三类"MCU 和面板不同步"的情况：
 *   1) SDA 被从机拉住（MCU 单独复位、TM1680 还带着旧 RAM 在跑）→ 9 时钟解锁；
 *   2) 重新探测；设备数和初始化时不一致 → 整机重新初始化；
 *   3) 设备数没变 → 幂等重发显示配置（COM/PWM/模式/SYS EN/LED ON），再重写当前帧。
 *      这样 TM1680 单独掉电/复位后（停在 SYS DIS 或显存被清）也能自己恢复。
 * 健康时不发 SYS DIS、不灭屏，对显示没有可见影响（同一帧重写）。 */
static void panel_health(void)
{
  uint8_t n;
  int ret;

  panel_diag.health_count++;

  if (tm1680_sda_idle() == 0u)
  {
    panel_diag.recover_count++;
    ret = (tm1680_bus_recover() != 0u) ? TM1680_OK : TM1680_ERR_BUS;
    PANEL_PRINTF("[PANEL] SDA held low (bus stuck) -> 9-clock recover %s\r\n",
           (ret == TM1680_OK) ? "ok" : "FAILED");
    if (ret != TM1680_OK)
    {
      panel_diag.last_err = TM1680_ERR_BUS;
      panel_diag.present = 0u;
      s_present = 0u;
      s_next_retry_tick = HAL_GetTick() + PANEL_RETRY_MS;
      panel_diag.retry_count++;
      return;
    }
  }

  n = tm1680_probe_all();
  if (n == 0u)
  {
    PANEL_PRINTF("[PANEL] health: no device now, reinit in %lums\r\n", (unsigned long)PANEL_RETRY_MS);
    panel_diag.last_err = tm1680_diag.err;
    panel_diag.present = 0u;
    s_present = 0u;
    s_next_retry_tick = HAL_GetTick() + PANEL_RETRY_MS;
    panel_diag.retry_count++;
    return;
  }

  if (n != panel_diag.dev_count)
  {
    PANEL_PRINTF("[PANEL] health: device count %lu -> %u, full reinit\r\n",
           (unsigned long)panel_diag.dev_count, (unsigned)n);
    ret = panel_configure(1u);
    panel_diag.dev_count = n;
    panel_diag.last_err = ret;
    if (ret != TM1680_OK)
    {
      panel_diag.present = 0u;
      s_present = 0u;
      s_next_retry_tick = HAL_GetTick() + PANEL_RETRY_MS;
      panel_diag.retry_count++;
      PANEL_PRINTF("[PANEL] health reinit failed err=%d, retry in %lums\r\n",
             (int)ret, (unsigned long)PANEL_RETRY_MS);
      return;
    }
    panel_refresh();
    return;
  }

  /* 设备数没变：幂等刷新配置 + 重写当前帧（探测时帧缓存被清零，refresh 会重画） */
  ret = panel_configure(0u);
  if (ret != TM1680_OK)
  {
    panel_diag.last_err = ret;
    panel_diag.present = 0u;
    s_present = 0u;
    s_next_retry_tick = HAL_GetTick() + PANEL_RETRY_MS;
    panel_diag.retry_count++;
    PANEL_PRINTF("[PANEL] health refresh failed err=%d, retry in %lums\r\n",
           (int)ret, (unsigned long)PANEL_RETRY_MS);
    return;
  }
  panel_diag.last_err = TM1680_OK;
  panel_refresh();
}

/* -------------------------------- 对外接口 -------------------------------- */
/* 显示数据类型的中文/英文短名，只用于串口日志 */
static const char *panel_mode_name(uint8_t mode)
{
  return (mode == 0u) ? "load(%)" : "power(W)";
}

void panel_demo_init(void)
{
  memset((void *)&panel_diag, 0, sizeof(panel_diag));
  panel_diag.magic = 0x50534C50u;   /* "PLSP" */

  s_present = 0u;
  s_next_retry_tick = 0u;
  s_last_health_tick = 0u;
  s_last_status_tick = 0u;
  s_last_refresh_tick = 0u;

  /* 默认显示占用率（模式 0），PB12 才切到功耗 */
  s_data_mode = 0u;
  s_preview = 0u;
  s_preview_target = 0u;
  s_preview_tick = 0u;
  panel_diag.data_mode = s_data_mode;

  /* 运行期亮度档（上电 5/16）与叠加槽清空 */
  s_duty          = PANEL_DUTY_BOOT;
  s_force_refresh = 0u;
  panel_diag.duty = s_duty;

  /* 息屏默认关、状态小数点默认全灭；control_ui 起来后再按需要打开 */
  s_screen_off          = 0u;
  s_dp_mask             = 0u;
  panel_diag.screen_off = 0u;
  panel_diag.dp_mask    = 0u;
  {
    uint8_t i;

    for (i = 0u; i < PANEL_UI_ROWS; i++)
    {
      (void)memcpy(s_overlay[i].text, "    ", 5u);
      s_overlay[i].until  = 0u;
      s_overlay[i].active = 0u;
      s_overlay[i].blink  = 0u;
      s_sticky[i][0]      = '\0';
    }
  }

  PANEL_PRINTF("\r\n[BOOT] panel: TM1680 soft-I2C SCL=PA4 SDA=PA5, PWM=5/16 (~1/3 of max), 3V3 from USB-5V buck\r\n");
  PANEL_PRINTF("[BOOT] perf monitor: host sends $CT,CU,GT,GU,MU,VU,CP,GP\\n over USB CDC\r\n");
  PANEL_PRINTF("[BOOT] M0: CPU%%/GPU%%/VRAM%% (B4 -> CPU-W/GPU-W)   M1: CPU C / GPU C / MEM%%   (no data -> ----)\r\n");
  PANEL_PRINTF("[BOOT] B4 = PB12: press -> 2s label preview (CPU/GPU/ULT%%/POW/VRAM/RAM) -> switch load%%<->power W\r\n");

  (void)panel_try_start();

  if (s_present != 0u)
  {
    /* 自检后立刻写下静态标号帧 */
    panel_refresh();
  }
}

void panel_demo_poll(void)
{
  uint32_t now = HAL_GetTick();
  uint8_t  busy;
  uint32_t period;

  if (s_present == 0u)
  {
    if ((int32_t)(now - s_next_retry_tick) >= 0)
    {
      if (panel_try_start() != 0u)
      {
        panel_refresh();
      }
    }
    return;
  }

  /* --- 预览计时：标签整批显示满 2 s 后切到目标数据类型 --- */
  if (s_preview != 0u)
  {
    if ((now - s_preview_tick) >= PANEL_PREVIEW_MS)
    {
      s_preview   = 0u;
      s_data_mode = s_preview_target;
      panel_diag.preview_active = 0u;
      panel_diag.data_mode      = s_data_mode;
      panel_diag.mode_switch_count++;
      s_force_refresh = 1u;
      PANEL_PRINTF("[UI] data type -> %s\r\n", panel_mode_name(s_data_mode));
    }
  }

  /* 周期健康检查：总线解锁 / 重新探测 / 幂等刷新配置和画面 */
  if ((now - s_last_health_tick) >= PANEL_HEALTH_MS)
  {
    s_last_health_tick = now;
    panel_health();
    if (s_present == 0u)
    {
      return;
    }
  }

  /* 每 10 s 一行面板状态：只接 USB 串口也能判断面板还活着 */
  if ((now - s_last_status_tick) >= PANEL_STATUS_MS)
  {
    s_last_status_tick = now;
    PANEL_PRINTF("[PANEL] present=%u dev=%lu flush=%lu health=%lu recover=%lu retry=%lu err=%d\r\n",
           (unsigned)s_present,
           (unsigned long)panel_diag.dev_count,
           (unsigned long)panel_diag.flush_count,
           (unsigned long)panel_diag.health_count,
           (unsigned long)panel_diag.recover_count,
           (unsigned long)panel_diag.retry_count,
           (int)panel_diag.last_err);
  }

  /* 瞬时槽到期：清掉并立刻重画一次，让"2 s 后回落"准时发生
   * （否则要等下一次 1 s 的常规刷新，最多迟 1 s） */
  {
    uint8_t i;

    for (i = 0u; i < PANEL_UI_ROWS; i++)
    {
      if ((s_overlay[i].active != 0u) &&
          ((int32_t)(s_overlay[i].until - now) <= 0))
      {
        s_overlay[i].active = 0u;
        s_force_refresh     = 1u;
      }
    }
  }

  /* 刷新节奏：有瞬时叠加/闪烁/预览时 100 ms，平时 1 s
   * （数据没变时只是重写同一帧，不闪屏；100 ms 只在 2 s 的交互窗口里付） */
  busy   = panel_ui_busy(now);
  period = (busy != 0u) ? PANEL_UI_REFRESH_MS : PANEL_REFRESH_MS;
  if ((s_force_refresh != 0u) || ((now - s_last_refresh_tick) >= period))
  {
    s_force_refresh     = 0u;
    s_last_refresh_tick = now;
    panel_refresh();
  }
}

/* ---------------------------- 叠加显示 / 亮度 API ---------------------------- */
/* 这四组接口由 control_ui 调用；面板不在线时只更新状态，不阻塞主循环。 */

static void panel_copy4(char dst[5], const char *src)
{
  uint8_t i;

  for (i = 0u; i < 4u; i++)
  {
    dst[i] = ((src != NULL) && (src[i] != '\0')) ? src[i] : ' ';
  }
  dst[4] = '\0';
}

void panel_demo_show(uint8_t row, const char *text4, uint16_t ms, uint8_t blink)
{
  if ((row >= PANEL_UI_ROWS) || (text4 == NULL))
  {
    return;
  }

  panel_copy4(s_overlay[row].text, text4);
  s_overlay[row].until  = HAL_GetTick() + (uint32_t)ms;
  s_overlay[row].active = 1u;
  s_overlay[row].blink  = (blink != 0u) ? 1u : 0u;

  s_force_refresh            = 1u;
  panel_diag.overlay_active  = 1u;
  panel_diag.ui_show_count++;
}

void panel_demo_set_sticky(uint8_t row, const char *text4)
{
  if (row >= PANEL_UI_ROWS)
  {
    return;
  }

  if (text4 == NULL)
  {
    s_sticky[row][0] = '\0';
  }
  else
  {
    panel_copy4(s_sticky[row], text4);
  }

  panel_diag.sticky_vram = (s_sticky[0][0] != '\0') ? 1u : 0u;
  panel_diag.sticky_ram  = (s_sticky[1][0] != '\0') ? 1u : 0u;
  s_force_refresh        = 1u;
}

void panel_demo_clear_transient(uint8_t row)
{
  if (row >= PANEL_UI_ROWS)
  {
    return;
  }

  s_overlay[row].active = 0u;
  s_force_refresh       = 1u;
}

void panel_demo_set_duty(uint8_t level)
{
  uint8_t n;
  uint8_t i;

  s_duty          = (level > 15u) ? 15u : level;
  panel_diag.duty = s_duty;

  if (s_present == 0u)
  {
    return;   /* 面板不在线：只存值，重连时 panel_configure() 会带出去 */
  }

  n = tm1680_count();
  for (i = 0u; i < n; i++)
  {
    (void)tm1680_set_duty_at(i, s_duty);
  }
}

uint8_t panel_demo_duty(void)
{
  return s_duty;
}

void panel_demo_toggle_data_type(void)
{
  uint32_t now = HAL_GetTick();

  if (s_present == 0u)
  {
    PANEL_PRINTF("[UI] B4 DOWN ignored: panel offline\r\n");
    return;
  }
  if (s_preview != 0u)
  {
    PANEL_PRINTF("[UI] B4 DOWN ignored: preview already running\r\n");
    return;
  }

  s_preview        = 1u;
  s_preview_target = (s_data_mode == 0u) ? 1u : 0u;
  s_preview_tick   = now;
  s_force_refresh  = 1u;

  panel_diag.preview_active = 1u;
  panel_diag.preview_count++;
  PANEL_PRINTF("[UI] B4 DOWN: preview 2s labels, then data type -> %s\r\n",
               panel_mode_name(s_preview_target));
}

/* -------------------------- 息屏 / 状态小数点 API --------------------------- */
/* control_ui 调用：语义层决定"什么时候熄屏、哪几行亮状态点"，显示层只负责怎么画。
 * 只改状态 + 置刷新标志，实际软 I2C 在下一轮 panel_demo_poll() 里下发
 * （状态变化到屏上生效最多一个 poll 周期，< 100 ms）。
 * 面板不在线时也只存状态；重连时 panel_try_start() 感知 s_screen_off，跳过全 8 自检、
 * 直接写空白帧 + 状态 DP，随后 panel_refresh() 再按新状态重画。 */
void panel_demo_set_screen(uint8_t off, uint8_t dp_mask)
{
  uint8_t new_off = (off != 0u) ? 1u : 0u;
  uint8_t new_dp  = (uint8_t)(dp_mask & (uint8_t)(PANEL_DP_CPU_TEMP | PANEL_DP_GPU_TEMP | PANEL_DP_VRAM));

  if ((new_off == s_screen_off) && (new_dp == s_dp_mask))
  {
    return;   /* 状态没变：control_ui 每轮都调也不会反复重画/刷日志 */
  }

  s_screen_off          = new_off;
  s_dp_mask             = new_dp;
  panel_diag.screen_off = (uint32_t)new_off;
  panel_diag.dp_mask    = (uint32_t)new_dp;
  s_force_refresh       = 1u;

  PANEL_PRINTF("[UI] screen %s dp=0x%02X\r\n",
               (new_off != 0u) ? "off (blank frame + dp)" : "on", (unsigned)new_dp);
}

uint8_t panel_demo_screen_off(void)
{
  return s_screen_off;
}

uint8_t panel_demo_dp_mask(void)
{
  return s_dp_mask;
}
