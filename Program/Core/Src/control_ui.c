/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    control_ui.c
  * @brief   三个旋钮 + 自带按钮的语义层：亮度 / 音量 / 音频输出设备 / 麦克风。
  *
  * 事件来源与显示去向分离：
  *   - 输入：knob_input（旋钮格数）、panel_keys（按钮按下沿）、host_link（PC 状态）；
  *   - 输出：panel_demo_show()/panel_demo_set_sticky()（显示）、panel_demo_set_duty()
  *           （面板 PWM 亮度）、host_link_send_*()（命令）。
  *
  * 亮度（E1/B1）完全本地：PA0 读数 → 线性映射 → 目标档，稳定 3 s 才落档，
  * 自动模式不弹数值；手动/切自动才在显存行显示 2 s。
  *
  * 音量/设备/麦克风（E2/B2/E3/B3）需要 PC 桥接执行：本地先乐观更新并显示，
  * 命令发出后等 PC 回 `!` 状态；500 ms 没等到就在对应行显示 XXXX 两秒。
 *
 * 息屏（B6 手动 / B5 自动 + PB1 人在）：本层算 `off` 与状态点 `dp_mask`，
 * 面板只负责画；PC 显示器用 `#S,0`/`#S,1`（无回执，队列忙时 100 ms 重试，最多 20 次）。
  ******************************************************************************
  */
/* USER CODE END Header */

#include "control_ui.h"
#include "adc_demo.h"
#include "host_link.h"
#include "knob_input.h"
#include "panel_demo.h"
#include "panel_keys.h"
#include "presence_link.h"
#include "main.h"

#include <stdio.h>
#include <string.h>

/* 串口打印闸门：g_serial_only_adc=1 时静默（调试 A0 用），逻辑照跑。 */
#define UI_PRINTF(...) do { if (g_serial_only_adc == 0u) { printf(__VA_ARGS__); } } while (0)

#define UI_MAGIC             0x49544355u   /* 'U' 'C' 'T' 'I' */

/* ------------------------------ 亮度映射常数 ------------------------------ */
/* PA0 实测（2026-11-12）：越暗读数越大，亮 ≈500、暗 ≈2000+；固定电阻阻值未标定，
 * 所以这里是经验线性映射，现场可改这三个常数。 */
#define UI_LDR_RAW_BRIGHT    500u     /* 亮环境读数 → 最高档 */
#define UI_LDR_RAW_DARK     2000u     /* 暗环境读数 → 最低档 */
#define UI_LDR_EMA_SHIFT       2u     /* EMA：约 2 s 收敛（ADC 本身 500 ms 出一帧） */
#define UI_LDR_SETTLE_MS    3000u     /* 目标档连续稳定这么久才真的落档（防抖） */
#define UI_LDR_POLL_MS       100u     /* 自动亮度计算周期 */

/* ------------------------------ 交互节奏 -------------------------------- */
#define UI_ECHO_TIMEOUT_MS   500u     /* 发出命令后等 PC 回显的超时 */
#define UI_TRANSIENT_MS     2000u     /* 瞬时显示时长（亮度/音量/设备名/AUTO/MIC） */
#define UI_SEND_GAP_MS        40u     /* 两条命令的最小间隔 */
#define UI_SNAPSHOT_RETRY_MS 2000u    /* 上电要快照的重试周期 */
#define UI_SNAPSHOT_MAX_TRIES 10u     /* 最多试这么多次就放弃 */
#define UI_DEV_STEP_SAT        9      /* 设备步数合并上限 */

/* ------------------------------- 息屏联动 ------------------------------- */
/* `#S` 没有回执（PC 读不到显示器真实状态），所以只保证"命令进了发送队列"：
 * 队列忙就 100 ms 后再试，最多试 UI_SCREEN_TRY_MAX 次（≈2 s）后放弃并计数。 */
#define UI_SCREEN_RETRY_MS   100u     /* `#S` 被 host_link 队列挡住时的重试间隔 */
#define UI_SCREEN_TRY_MAX     20u     /* 最多试这么多次（≈2 s）就放弃 */

/* --------------------------- 状态行 `#H`（2026-12-05） --------------------- */
/* 状态行纯观测：变化立即发一次，无变化每 5 s 心跳一次。低优先级，队列忙就丢。 */
#define UI_STATUS_PERIOD_MS 5000u

/* --------------------------- 旋钮 → 功能映射 ----------------------------- */
/* **PCB 装壳后旋钮顺序变了只改这里**：数组下标是旋钮通道（KNOB_CH_E1/E2/E3），
 * 值是功能。三种功能各只需要出现一次。 */
#define UI_FUNC_BRIGHT  0u
#define UI_FUNC_VOLUME  1u
#define UI_FUNC_DEVICE  2u

static const uint8_t s_func_map[KNOB_CH_COUNT] =
{
  UI_FUNC_BRIGHT,   /* KNOB_CH_E1 */
  UI_FUNC_VOLUME,   /* KNOB_CH_E2 */
  UI_FUNC_DEVICE,   /* KNOB_CH_E3 */
};

/* ------------------------------ 命令 family ------------------------------ */
#define UI_FAM_V 0u   /* 音量（回显 !V 或 !S） */
#define UI_FAM_M 1u   /* 扬声器静音（回显 !V / !S） */
#define UI_FAM_Q 2u   /* 麦克风静音（回显 !Q / !S） */
#define UI_FAM_D 3u   /* 设备切换（回显 !D / !S） */
#define UI_FAM_COUNT 4u

#define WANT_VOL 0x01u
#define WANT_SPK 0x02u
#define WANT_MIC 0x04u
#define WANT_DEV 0x08u

volatile control_ui_diag_t control_diag;
volatile uint32_t          control_debug_ldr_raw;

/* 亮度状态 */
static uint8_t  s_mode;
static uint8_t  s_level;         /* 当前 PWM 档 */
static uint32_t s_auto_tick;
static uint32_t s_target;        /* 自动模式算出的目标档 */
static uint32_t s_target_tick;
static uint8_t  s_stable;
static uint8_t  s_ever_applied;  /* 0 = 还没落过档（第一次不等 3 s） */
static int32_t  s_ema;
static uint8_t  s_ema_valid;

/* PC 状态镜像（PC 回显或本地乐观更新） */
static uint8_t  s_vol;
static uint8_t  s_spk_mute;
static uint8_t  s_mic_mute;
static uint8_t  s_mic_count;
static uint8_t  s_dev_idx;
static uint8_t  s_dev_count;
static char     s_dev_name[HOST_DEV_NAME_LEN + 1u];
static uint32_t s_seen_seq;
static uint32_t s_snap_tick;
static uint8_t  s_snap_tries;

/* 命令外发箱：want 位 + 最新值；发送受 UI_SEND_GAP_MS 与"上一条是否还在队列里"约束 */
static uint8_t  s_want;
static uint32_t s_want_since;   /* s_want 从 0 变非 0 的时刻（0 = 当前没有挂起命令） */
static uint8_t  s_want_vol;
static uint8_t  s_want_spk;
static uint8_t  s_want_mic;
static int8_t   s_want_dev;
static uint32_t s_last_send_tick;
static uint8_t  s_pend[UI_FAM_COUNT];
static uint32_t s_pend_tick[UI_FAM_COUNT];

/* ---- 息屏：B6 手动息屏、B5 自动息屏开关、人在联动（见文件尾 ui_screen_poll） ----
 * 产品规则：手动优先（手动期间自动暂停）；有人立即亮；无人持续 >= 延时才灭；
 * 自动被关闭时立即亮、重新打开时重新计时。面板与 PC 显示器永远同向。 */
static uint8_t  s_screen_manual;   /* 1 = 手动息屏已打开（B6 按下后） */
static uint8_t  s_screen_auto_on;  /* 1 = 自动息屏已启用（B5，上电默认 1） */
static uint8_t  s_screen_off;      /* 1 = 当前由程序控制熄灭（面板 + PC 显示器） */
static uint8_t  s_off_cause;       /* 上一轮熄灭原因：0 = 亮，1 = B6 手动，2 = 自动无人，3 = PC 熄屏 */
static uint8_t  s_absent_valid;    /* 0 = 还没开始计"连续无人" */
static uint32_t s_absent_tick;     /* "连续无人"的起点 tick */

/* 显示层同步：只在 (off, dp_mask) 变化时调 panel_demo_set_screen()，不每轮碰 I²C */
static uint8_t  s_panel_valid;     /* 0 = 还没下发过 */
static uint8_t  s_panel_off;
static uint8_t  s_panel_dp;

/* `#S` 外发（独立于 ui_flush_outbox 的 want 位）：只在边沿进入，失败重试 */
static uint8_t  s_cmd_active;      /* 1 = 有一条 `#S` 在等发/重试中 */
static uint8_t  s_cmd_off;         /* 待发命令对应的 off（发出去的是 !s_cmd_off） */
static uint8_t  s_cmd_off_prev;    /* 最近一次入队的 off；0xFF = 未知（上电首次） */
static uint8_t  s_cmd_tries;       /* 已重试的次数（首次尝试不计） */
static uint32_t s_cmd_tick;        /* 上次尝试的 tick */
static uint8_t  s_resend_on_sync;  /* 1 = 有命令没发出去过，等桥接连上再补发 */
static uint8_t  s_host_was_valid;  /* 1 = 已经见过 host_state.valid==1 */
static uint32_t s_wake_seen;       /* 已处理的 host_state.display_wake_seq（外部唤醒显示器） */

/* ---- 游戏模式（`!G,1`，2026-12-05）与状态行 `#H`（每 5 s / 变化时发） ----
 * 游戏模式：暂停自动息屏计时与关屏、不再产生自动 `#S`、面板保持点亮、抑制 HID 鼠标
 * 唤醒（B6 手动息屏仍有效，仍发 `#S,0`/`#S,1`）。退出后按当前人在/手动状态立即重评。 */
static uint8_t  s_game_seen;       /* 上一轮的 host_link_game_mode()，用于进入/退出边沿 */
static uint8_t  s_status_valid;    /* 0 = 还没发过 `#H`（上电第一轮必发） */
static uint8_t  s_status_present;  /* 上次发出去的 present */
static uint8_t  s_status_off;      /* 上次发出去的 off */
static uint8_t  s_status_auto;     /* 上次发出去的 auto */
static uint8_t  s_status_cause;    /* 上次发出去的 cause（熄灭原因） */
static uint32_t s_status_tick;     /* 上次发 `#H` 的 tick（心跳计时） */

/* ------------------------------ 小工具 ------------------------------ */

static uint8_t ui_clamp_u8(int32_t v, uint8_t lo, uint8_t hi)
{
  if (v < (int32_t)lo)
  {
    return lo;
  }
  if (v > (int32_t)hi)
  {
    return hi;
  }
  return (uint8_t)v;
}

/* 3 位十进制右对齐 + 单位，正好 4 个字符（与面板性能行同一格式） */
static void ui_fmt_three(char out[5], uint32_t value, char unit)
{
  if (value > 999u)
  {
    value = 999u;
  }
  out[0] = (value >= 100u) ? (char)('0' + (value / 100u)) : ' ';
  out[1] = (value >= 10u)  ? (char)('0' + ((value / 10u) % 10u)) : ' ';
  out[2] = (char)('0' + (value % 10u));
  out[3] = unit;
  out[4] = '\0';
}

/* 把 1..4 个字符补成 4 位（不足补空格） */
static void ui_pad4(char out[5], const char *src)
{
  uint8_t i = 0u;

  while ((src[i] != '\0') && (i < HOST_DEV_NAME_LEN))
  {
    out[i] = src[i];
    i++;
  }
  for (; i < HOST_DEV_NAME_LEN; i++)
  {
    out[i] = ' ';
  }
  out[HOST_DEV_NAME_LEN] = '\0';
}

/* 亮度档 → 相对当前上限的百分比（上限档 = 100%，下限档 = MIN*100/MAX） */
static uint32_t ui_bright_pct(uint8_t level)
{
  return ((uint32_t)level * 100u + (UI_DUTY_MAX / 2u)) / UI_DUTY_MAX;
}

static void ui_show(uint8_t row, const char *text4)
{
  panel_demo_show(row, text4, UI_TRANSIENT_MS, 0u);
  control_diag.transient_count++;
}

static void ui_show_bright(void)
{
  char buf[5];

  ui_fmt_three(buf, ui_bright_pct(s_level), '%');
  ui_show(UI_ROW_VRAM, buf);
}

static void ui_show_vol(void)
{
  char buf[5];

  if (s_vol == HOST_VOL_UNKNOWN)
  {
    return;   /* 还没和 PC 同步过：不弹 0% 这种会误导的数值 */
  }
  ui_fmt_three(buf, (uint32_t)s_vol, '%');
  ui_show(UI_ROW_VRAM, buf);
}

static void ui_show_dev(void)
{
  char buf[5];

  if (s_dev_count < 2u)
  {
    /* 没有可切换的目标：闪烁当前设备名（并计数，方便串口确认） */
    ui_pad4(buf, s_dev_name);
    panel_demo_show(UI_ROW_RAM, buf, UI_TRANSIENT_MS, 1u);
    control_diag.blink_count++;
    return;
  }
  ui_pad4(buf, s_dev_name);
  ui_show(UI_ROW_RAM, buf);
}

static void ui_apply_sticky(void)
{
  panel_demo_set_sticky(UI_ROW_VRAM, (s_spk_mute != 0u) ? "MUTE" : NULL);
  panel_demo_set_sticky(UI_ROW_RAM,  (s_mic_mute != 0u) ? "MUTE" : NULL);
}

/* 本次实际使用的自动息屏延时：上位机 `!T,<ms>` 下发过且合法就用它，
 * 否则（没下发/越界/桥接没跑）用缺省 UI_SCREEN_OFF_MS_DEFAULT（10 s）。 */
static uint32_t ui_screen_off_ms(void)
{
  uint32_t ms = (uint32_t)host_state.screen_off_ms;

  if ((ms < HOST_SCREEN_OFF_MS_MIN) || (ms > HOST_SCREEN_OFF_MS_MAX))
  {
    ms = UI_SCREEN_OFF_MS_DEFAULT;
  }
  return ms;
}

static void ui_diag_push(void)
{
  control_diag.bright_mode = s_mode;
  control_diag.bright_level = s_level;
  control_diag.bright_target = s_target;
  control_diag.vol = s_vol;
  control_diag.spk_mute = s_spk_mute;
  control_diag.mic_mute = s_mic_mute;
  control_diag.mic_count = s_mic_count;
  control_diag.dev_idx = s_dev_idx;
  control_diag.dev_count = s_dev_count;
  control_diag.screen_manual  = s_screen_manual;
  control_diag.screen_auto_on = s_screen_auto_on;
  control_diag.screen_off_ms  = ui_screen_off_ms();
  (void)memcpy((void *)control_diag.dev_name, s_dev_name, sizeof(s_dev_name));
}

/* ------------------------------ 亮度 ------------------------------ */

static void ui_set_mode(uint8_t mode)
{
  s_mode = mode;
  control_diag.bright_mode = mode;
}

static void ui_bright_apply(uint8_t level)
{
  s_level = level;
  control_diag.bright_level = level;
  panel_demo_set_duty(level);
}

/* 自动模式：环境光 → 目标档。目标连续稳定 UI_LDR_SETTLE_MS 才落档；
 * 刚切到自动/刚上电时第一次不等，立刻跟随。 */
static void ui_auto_bright_poll(uint32_t now)
{
  uint32_t raw;
  uint32_t span;
  uint32_t t;
  uint32_t target;

  if (s_mode != UI_BRIGHT_MODE_AUTO)
  {
    return;
  }
  if ((now - s_auto_tick) < UI_LDR_POLL_MS)
  {
    return;
  }
  s_auto_tick = now;

  raw = control_debug_ldr_raw;
  if (raw == 0u)
  {
    if (adc_diag.sample_count == 0u)
    {
      return;   /* ADC 还没采到数据 */
    }
    raw = adc_diag.avg;
  }
  control_diag.ldr_raw = raw;

  if (raw < UI_LDR_RAW_BRIGHT)
  {
    raw = UI_LDR_RAW_BRIGHT;
  }
  if (raw > UI_LDR_RAW_DARK)
  {
    raw = UI_LDR_RAW_DARK;
  }

  if (s_ema_valid == 0u)
  {
    s_ema       = (int32_t)raw;
    s_ema_valid = 1u;
  }
  else
  {
    s_ema += ((int32_t)raw - s_ema) >> UI_LDR_EMA_SHIFT;
  }
  control_diag.ldr_ema = (uint32_t)s_ema;

  /* t: 0..1000（暗 → 0，亮 → 1000） */
  span = UI_LDR_RAW_DARK - UI_LDR_RAW_BRIGHT;
  t    = (uint32_t)((int32_t)UI_LDR_RAW_DARK - s_ema) * 1000u / span;

  target = (uint32_t)UI_DUTY_MIN +
           (t * (UI_DUTY_MAX - UI_DUTY_MIN) + 500u) / 1000u;
  control_diag.bright_target = target;

  if (target != s_target)
  {
    s_target      = target;
    s_target_tick = now;
    s_stable      = 0u;
  }
  else if ((now - s_target_tick) >= UI_LDR_SETTLE_MS)
  {
    s_stable = 1u;
  }

  if ((target != (uint32_t)s_level) && ((s_stable != 0u) || (s_ever_applied == 0u)))
  {
    ui_bright_apply((uint8_t)target);
    s_ever_applied = 1u;
    control_diag.auto_apply++;
    UI_PRINTF("[UI] auto %u/%u r=%lu\r\n",
              (unsigned)target, (unsigned)UI_DUTY_MAX,
              (unsigned long)control_diag.ldr_raw);
  }
}

/* --------------------------- 命令外发与回显 --------------------------- */

static void ui_mark_pend(uint8_t fam, uint32_t now)
{
  s_pend[fam]      = 1u;
  s_pend_tick[fam] = now;
}

/* 按"设备 → 音量 → 麦克风 → 扬声器"的顺序把最新值发出去；
 * 上一条命令还卡在 host_link 队列里就下次再来（不丢命令）。
 * 连"发出"都做不到（CDC 没枚举 / 上一条一直卡着）超过 UI_ECHO_TIMEOUT_MS 时，
 * 按"没有回显"处理：该行显示 XXXX 两秒并放弃这次命令。 */
static void ui_flush_outbox(uint32_t now)
{
  if (s_want == 0u)
  {
    s_want_since = 0u;
    return;
  }
  if (s_want_since == 0u)
  {
    s_want_since = now;
  }
  if ((now - s_want_since) >= UI_ECHO_TIMEOUT_MS)
  {
    uint8_t row = ((s_want & (WANT_MIC | WANT_DEV)) != 0u) ? UI_ROW_RAM : UI_ROW_VRAM;

    panel_demo_show(row, "XXXX", UI_TRANSIENT_MS, 0u);
    control_diag.echo_timeout++;
    s_want       = 0u;
    s_want_dev   = 0;
    s_want_since = 0u;
    UI_PRINTF("[UI] nosend XXXX\r\n");
    return;
  }
  if ((now - s_last_send_tick) < UI_SEND_GAP_MS)
  {
    return;
  }

  if ((s_want & WANT_DEV) != 0u)
  {
    if (host_link_send_dev(s_want_dev) != 0u)
    {
      s_want        &= (uint8_t)~WANT_DEV;
      s_want_dev     = 0;
      s_last_send_tick = now;
      control_diag.cmd_dev++;
      ui_mark_pend(UI_FAM_D, now);
    }
    return;
  }

  if ((s_want & WANT_VOL) != 0u)
  {
    if (host_link_send_vol(s_want_vol) != 0u)
    {
      s_want        &= (uint8_t)~WANT_VOL;
      s_last_send_tick = now;
      control_diag.cmd_vol++;
      ui_mark_pend(UI_FAM_V, now);
    }
    return;
  }

  if ((s_want & WANT_MIC) != 0u)
  {
    if (host_link_send_mic(s_want_mic) != 0u)
    {
      s_want        &= (uint8_t)~WANT_MIC;
      s_last_send_tick = now;
      control_diag.cmd_mic++;
      ui_mark_pend(UI_FAM_Q, now);
    }
    return;
  }

  if ((s_want & WANT_SPK) != 0u)
  {
    if (host_link_send_spk(s_want_spk) != 0u)
    {
      s_want        &= (uint8_t)~WANT_SPK;
      s_last_send_tick = now;
      control_diag.cmd_spk++;
      ui_mark_pend(UI_FAM_M, now);
    }
    return;
  }
}

/* 回显超时：该行显示 XXXX 两秒，提示"命令没被 PC 确认" */
static void ui_echo_timeout_poll(uint32_t now)
{
  uint8_t row;

  for (uint8_t fam = 0u; fam < UI_FAM_COUNT; fam++)
  {
    if (s_pend[fam] == 0u)
    {
      continue;
    }
    if ((now - s_pend_tick[fam]) < UI_ECHO_TIMEOUT_MS)
    {
      continue;
    }
    s_pend[fam] = 0u;
    control_diag.echo_timeout++;
    row = ((fam == UI_FAM_Q) || (fam == UI_FAM_D)) ? UI_ROW_RAM : UI_ROW_VRAM;
    panel_demo_show(row, "XXXX", UI_TRANSIENT_MS, 0u);
    UI_PRINTF("[UI] echo to %u XXXX\r\n", (unsigned)fam);
  }
}

/* PC 状态到达：更新镜像、清掉对应挂起、刷新常驻 MUTE。
 * 注意：外部改的静音/音量**不弹瞬时显示**，只更新常驻状态。 */
static void ui_sync_from_host(void)
{
  uint8_t kind;

  if (host_state.seq == s_seen_seq)
  {
    return;
  }
  s_seen_seq = host_state.seq;
  kind       = (uint8_t)host_state.last_kind;
  control_diag.state_sync++;

  if ((kind == 'S') || (kind == 'V'))
  {
    s_vol           = host_state.vol;
    s_spk_mute      = host_state.spk_mute;
    s_pend[UI_FAM_V] = 0u;
    s_pend[UI_FAM_M] = 0u;
  }
  if ((kind == 'S') || (kind == 'Q'))
  {
    s_mic_mute  = host_state.mic_mute;
    s_mic_count = host_state.mic_count;
    s_pend[UI_FAM_Q] = 0u;
  }
  if ((kind == 'S') || (kind == 'D'))
  {
    s_dev_idx   = host_state.dev_idx;
    s_dev_count = host_state.dev_count;
    (void)memcpy(s_dev_name, (const void *)host_state.dev_name, sizeof(s_dev_name));
    s_pend[UI_FAM_D] = 0u;

    /* 只有"刚切完设备"的回执才弹短名；每 2 s 的 !S 快照只静默更新镜像，
     * 否则内存行会被设备名长期占着。 */
    if (kind == 'D')
    {
      ui_show_dev();
    }
  }

  ui_apply_sticky();
  ui_diag_push();
}

/* 上电/重连后主动要一次快照，最多重试 UI_SNAPSHOT_MAX_TRIES 次 */
static void ui_snapshot_poll(uint32_t now)
{
  if (host_state.valid != 0u)
  {
    return;
  }
  if (s_snap_tries >= UI_SNAPSHOT_MAX_TRIES)
  {
    return;
  }
  if (s_snap_tries > 0u)
  {
    if ((now - s_snap_tick) < UI_SNAPSHOT_RETRY_MS)
    {
      return;
    }
  }
  s_snap_tick = now;
  s_snap_tries++;
  host_link_request_snapshot();
}

/* ------------------------------ 按键 ------------------------------ */

/* 亮度 AUTO/MANUAL 切换。面板实物：这个按钮在“亮度旋钮 E1”旁边（引脚 B2=PB6），
 * 2026-11-25 按用户重新接线后的顺序把语义从 B1 挪到 B2，见 control_ui_poll 的分发注释。 */
static void ui_on_bright_key(void)
{
  if (s_mode == UI_BRIGHT_MODE_AUTO)
  {
    ui_set_mode(UI_BRIGHT_MODE_MANUAL);
    control_diag.mode_switches++;
    UI_PRINTF("[UI] bright MANUAL\r\n");
    ui_show_bright();
  }
  else
  {
    ui_set_mode(UI_BRIGHT_MODE_AUTO);
    control_diag.mode_switches++;
    s_ema_valid    = 0u;
    s_stable       = 0u;
    s_ever_applied = 0u;
    UI_PRINTF("[UI] bright AUTO\r\n");
    ui_show(UI_ROW_VRAM, "AUTO");
  }
}

/* 扬声器静音。面板实物：这个按钮在“音量旋钮 E2”旁边（引脚 B1=PB7）。 */
static void ui_on_spk_key(void)
{
  s_spk_mute ^= 1u;
  s_want_spk  = s_spk_mute;
  s_want     |= WANT_SPK;
  ui_apply_sticky();
  control_diag.spk_mute = s_spk_mute;

  UI_PRINTF("[UI] spk mute %u\r\n", (unsigned)s_spk_mute);
  if (s_spk_mute == 0u)
  {
    ui_show_vol();
  }
  else
  {
    /* 刚转过音量时那一行还挂着 2 s 的音量数值（瞬时槽优先于常驻槽），
     * 按静音要立刻看到 MUTE：把瞬时槽清掉，让常驻 MUTE 马上露出来。 */
    panel_demo_clear_transient(UI_ROW_VRAM);
  }
}

/* 麦克风闭麦。面板实物：这个按钮在最左边（引脚 B3=PA10，挨着设备旋钮 E3）。 */
static void ui_on_mic_key(void)
{
  s_mic_mute ^= 1u;
  s_want_mic  = s_mic_mute;
  s_want     |= WANT_MIC;
  ui_apply_sticky();
  control_diag.mic_mute = s_mic_mute;

  UI_PRINTF("[UI] mic mute %u\r\n", (unsigned)s_mic_mute);
  if (s_mic_mute == 0u)
  {
    ui_show(UI_ROW_RAM, "MIC ");
  }
  else
  {
    /* 同 ui_on_spk_key：刚转过设备旋钮时那一行还挂着 2 s 的设备名，
     * 静音后要立刻看到 MUTE。 */
    panel_demo_clear_transient(UI_ROW_RAM);
  }
}

/* ------------------------------ 息屏 ------------------------------ */

/* B6：手动息屏开/关（独立按钮物理上→下 B6/B5/B4，B6 是最上面那个）。
 * 这里只翻转"意图"，真正的面板/显示器动作由同一轮的 ui_screen_poll() 统一做，
 * 保证手动与自动两条路径不会各调一次 panel_demo_set_screen()/host_link_send_screen()。 */
static void ui_on_screen_key(void)
{
  /* 屏幕黑着如果是 PC 报来的（`!X,0` 锁存），这一下当作"我要亮"：清锁存 + 退出手动，
   * 让本轮状态机算出 off=0 并发 `#S,1`。否则 off 被外部状态钉在 1，B6 看起来完全失灵。 */
  if (host_link_display_off() != 0u)
  {
    host_link_clear_display_off();
    s_screen_manual = 0u;
    s_absent_valid  = 0u;
    UI_PRINTF("[UI] B6 clears host display-off -> on\r\n");
    return;
  }

  s_screen_manual ^= 1u;
  s_absent_valid   = 0u;   /* 手动期间不计"连续无人"，退出手动后自动逻辑重新计时 */

  UI_PRINTF("[UI] manual screen %u\r\n", (unsigned)s_screen_manual);
}

/* B5：自动息屏开关（上电默认开）。
 * 关掉自动 → 立即恢复屏幕（同一轮 ui_screen_poll 算出 off=0）；
 * 再打开 → 重新计时（s_absent_valid 清零），不会因为"之前无人很久"马上灭屏。 */
static void ui_on_auto_key(void)
{
  /* 关掉自动 = "我要屏幕亮"，同样先清掉 PC 报来的 `!X,0` 锁存（见 ui_on_screen_key）。 */
  if ((s_screen_auto_on != 0u) && (host_link_display_off() != 0u))
  {
    host_link_clear_display_off();
    s_screen_manual = 0u;
  }

  s_screen_auto_on ^= 1u;
  s_absent_valid    = 0u;

  UI_PRINTF("[UI] auto screen %u\r\n", (unsigned)s_screen_auto_on);
}

/* off 变化时排一条 `#S`：命令方向与 off 相反（off=1 表示"要关屏"，发 `#S,0`）。
 * 先记下 s_cmd_off_prev，避免每轮重复入队；发不出去由 ui_screen_outbox() 重试。 */
static void ui_screen_queue_cmd(uint32_t now, uint8_t off)
{
  s_cmd_active   = 1u;
  s_cmd_off      = off;
  s_cmd_off_prev = off;
  s_cmd_tries    = 0u;
  s_cmd_tick     = now;
}

/* `#S` 外发重试（独立于 ui_flush_outbox 的 want 位）：
 *   - 只在屏幕状态变化的边沿进入，不在每轮里发命令（不每轮碰串口/I²C）；
 *   - host_link_send_screen() 返回 0 = 上一条命令还卡在 host_link 的 1 深队列里，
 *     100 ms 后重试，最多重试 UI_SCREEN_TRY_MAX 次；之后放弃并计数，屏幕状态本身不受影响；
 *   - 桥接没跑（CDC 没枚举）时一直发不出去，靠"host_state.valid 0→1 补发"兜底。 */
static void ui_screen_outbox(uint32_t now)
{
  if (s_cmd_active == 0u)
  {
    return;
  }
  if ((s_cmd_tries != 0u) && ((now - s_cmd_tick) < UI_SCREEN_RETRY_MS))
  {
    return;
  }
  s_cmd_tick = now;

  if (host_link_send_screen(s_cmd_off) != 0u)
  {
    s_cmd_active = 0u;
    s_cmd_tries  = 0u;
    control_diag.screen_cmd_ok++;
    return;
  }

  s_cmd_tries++;
  if (s_cmd_tries > UI_SCREEN_TRY_MAX)   /* 首次尝试不算，之后最多重试 20 次（≈2 s） */
  {
    s_cmd_active     = 0u;
    s_cmd_tries      = 0u;
    s_resend_on_sync = 1u;   /* 等桥接连上（valid 0→1）再补发一次 */
    control_diag.screen_cmd_fail++;
    UI_PRINTF("[UI] #S nosend off=%u\r\n", (unsigned)s_cmd_off);
  }
}

/* 息屏主状态机：每轮调一次，但只有状态变化才碰显示层与发送层。
 *   - 手动优先：s_screen_manual != 0 时恒为"灭"，自动逻辑暂停且不计时；
 *   - 游戏模式：`!G,1` 期间恒为"亮"，自动计时/关屏全部暂停，不产生任何自动 `#S`；
 *   - 非自动 / 有人：恒为"亮"，清掉"连续无人"计时（有人 = 立即亮）；
 *   - 自动 + 无人：从"开始无人"计时，满延时才灭。
 * off 同时决定面板整屏熄灭与 `#S` 方向，两者永远同向（不会出现黑面板 + 亮显示器）。 */
static void ui_screen_poll(uint32_t now, uint8_t screen_keys)
{
  uint8_t  off = 0u;
  uint8_t  dp;
  uint32_t off_ms = ui_screen_off_ms();
  uint32_t wake_seq = host_state.display_wake_seq;
  uint8_t  external_wake = (wake_seq != s_wake_seen);
  uint8_t  present = presence_link_level();
  uint8_t  game = host_link_game_mode();   /* `!G,1` 游戏模式（2026-12-05） */
  uint8_t  game_entered = 0u;
  uint8_t  host_disp_off = host_link_display_off();  /* `!X,0`：PC 报告显示器已熄灭（2026-12-05） */
  uint8_t  cause = 0u;     /* 本轮熄灭原因：0 = 亮，1 = B6 手动，2 = 自动无人，3 = PC 熄屏 */
  uint8_t  prev_cause = s_off_cause;   /* 上一轮的原因（判断"刚从 PC 熄屏回来"） */

  control_diag.screen_off_ms  = off_ms;
  control_diag.screen_manual  = s_screen_manual;
  control_diag.screen_auto_on = s_screen_auto_on;

  /* 游戏模式边沿（`!G`）：
   *   进入 → 取消可能还挂着的 HID 鼠标唤醒请求（游戏模式绝不让面板冒充输入去点亮
   *          显示器）；清"连续无人"计时（下面 off 恒 0，用不到它）；
   *   退出 → 同样清计时，下一段逻辑按"当前人在/手动状态"从头评估（立即生效）。 */
  if (game != s_game_seen)
  {
    game_entered   = game;
    s_game_seen    = game;
    s_absent_valid = 0u;
    s_absent_tick  = now;
    if (game != 0u)
    {
      panel_wake_cancel();
      panel_wake_set_enabled(0u);   /* 连 HID 层还没发出的移动请求一起撤销 */
      control_diag.game_enter++;
      UI_PRINTF("[UI] game mode ON\r\n");
    }
    else
    {
      panel_wake_set_enabled(1u);
      control_diag.game_exit++;
      UI_PRINTF("[UI] game mode OFF\r\n");
    }
  }
  control_diag.game_mode = game;

  /* PC 侧用 Windows 电源通知检测到"显示器被外部唤醒"（鼠标/键盘等任何方式）：
   * 解除手动/自动息屏，面板恢复显示。下面 off 从 1→0 的边沿还会补发一条 `#S,1`
   * （幂等：显示器本来已经亮着，只是让 PC 侧状态与 MCU 保持一致）。 */
  if (external_wake != 0u)
  {
    s_wake_seen = wake_seq;
    if (s_screen_off != 0u)
    {
      s_screen_manual = 0u;
      s_absent_valid  = 0u;
      s_absent_tick   = now;
      control_diag.screen_wake++;
      UI_PRINTF("[UI] screen wake -> panel on (display woken externally)\r\n");
    }
  }

  /* `!X,0`：PC 说显示器已经灭了（Windows 自己熄屏 / 锁屏超时 / PC 确认关屏）。
   * 优先级最高：面板必须跟着黑，否则"屏幕黑了、面板还在刷性能数字"。
   * 游戏模式也不例外——和 B6 手动息屏在游戏模式下仍然有效是同一条理由（外部事实优先）。
   * 与其它原因的关键区别：这条**不发** `#S`，显示器电源是 PC 在管。 */
  if (host_disp_off != 0u)
  {
    off            = 1u;
    cause          = 3u;
    s_absent_valid = 0u;
  }
  else if (s_screen_manual != 0u)
  {
    off            = 1u;
    cause          = 1u;
    s_absent_valid = 0u;
  }
  else if (game != 0u)
  {
    /* 游戏模式：自动息屏计时与关屏全部暂停，面板恒亮（B6 手动息屏在上一个分支优先，
     * 游戏模式下仍然有效）。不产生任何自动 `#S`。 */
    off            = 0u;
    s_absent_valid = 0u;
  }
  else if ((s_screen_auto_on == 0u) || (present != 0u))
  {
    s_absent_valid = 0u;   /* 非自动 或 有人：亮屏并重新计时 */
  }
  else
  {
    if (s_absent_valid == 0u)
    {
      s_absent_valid = 1u;
      s_absent_tick  = now;
    }
    off = ((now - s_absent_tick) >= off_ms) ? 1u : 0u;
    cause = (off != 0u) ? 2u : 0u;
  }

  s_off_cause = cause;

  if (off != s_screen_off)
  {
    if (off != 0u)
    {
      panel_wake_cancel();
      control_diag.screen_off_count++;
      if (cause == 3u)
      {
        /* PC 自己熄屏：面板跟随黑，但这不是"自动无人"也不是"手动"，不计入自动计数。 */
        UI_PRINTF("[UI] screen off host\r\n");
      }
      else
      {
        if (s_screen_manual == 0u)
        {
          control_diag.screen_auto_off++;
        }
        UI_PRINTF("[UI] screen off %s\r\n", (s_screen_manual != 0u) ? "manual" : "auto");
      }
    }
    else
    {
      /* !W takes precedence over simultaneous local input; never echo it as HID input.
       * 游戏模式也不发 HID 鼠标唤醒：面板亮屏不能当成输入事件去点亮显示器。 */
      if ((game == 0u) && (external_wake == 0u) &&
          ((screen_keys != 0u) || (present != 0u)))
      {
        panel_wake_start();
      }
      UI_PRINTF("[UI] screen on\r\n");
    }
    s_screen_off = off;
  }

  /* 状态指示 DP（由本层算好交给显示层）：
   *   手动息屏        → CPU 温度行 DP；
   *   自动被关闭      → GPU 温度行 DP；
   *   程序控制熄灭    → 显存行 DP（手动/自动都算）。 */
  dp = 0u;
  if (s_screen_manual != 0u)
  {
    dp |= PANEL_DP_CPU_TEMP;
  }
  if (s_screen_auto_on == 0u)
  {
    dp |= PANEL_DP_GPU_TEMP;
  }
  if (off != 0u)
  {
    dp |= PANEL_DP_VRAM;
  }

  if ((s_panel_valid == 0u) || (off != s_panel_off) || (dp != s_panel_dp))
  {
    s_panel_valid = 1u;
    s_panel_off   = off;
    s_panel_dp    = dp;
    panel_demo_set_screen(off, dp);
  }

  /* 桥接刚连上（host_state.valid 0→1）时，如果之前有 `#S` 因发不出去而放弃过，
   * 补发一次当前期望状态，让 PC 显示器与面板对齐（正常路径不重复发）。 */
  if ((host_state.valid != 0u) && (s_host_was_valid == 0u))
  {
    s_host_was_valid = 1u;
    if (s_resend_on_sync != 0u)
    {
      s_resend_on_sync = 0u;
      /* 游戏模式下不补发 `#S`：显示器由 PC/游戏决定（与进入游戏模式时不发 `#S,1`
       * 同一条规则）。退出游戏模式后由正常的 off 边沿重新对齐。 */
      if (game == 0u)
      {
        s_cmd_off_prev = 0xFFu;   /* "未知" → 下面重新入队一次 */
      }
    }
  }

  /* 命令边沿：上电时 s_cmd_off_prev = 0xFF（未知），所以第一轮一定补发 `#S,1`，
   * 把上一次运行（或烧录前手动息屏）可能关掉的 PC 显示器拉回"亮"，与固件初始
   * 状态（不灭屏）一致；之后只在 off 真正变化时才发，不会每轮发命令。
   *
   * 游戏模式例外（2026-12-05）：**刚进入游戏模式**且之前是自动息屏时，面板要恢复
   * 显示但**不发** `#S,1`（显示器由 PC/游戏自己决定）；顺手取消可能还在重试的自动
   * `#S,0`，避免游戏里被关屏。B6 手动息屏的 `#S,0`/`#S,1` 不在此列（仍正常发）。 */
  if (off != s_cmd_off_prev)
  {
    if ((cause == 3u) || (prev_cause == 3u))
    {
      /* PC 自己熄屏 / 自己亮屏（`!X`）：只同步期望值，**不发** `#S`。
       * 显示器电源是 PC 在管，面板反向发命令会形成"PC 关屏 → 面板发 #S → PC 再关屏"
       * 的回环；顺手取消可能还在重试的旧 `#S`，因为它描述的状态已经过时。 */
      s_cmd_active   = 0u;
      s_cmd_tries    = 0u;
      s_cmd_off_prev = off;
      UI_PRINTF("[UI] host display: no #S (off=%u)\r\n", (unsigned)off);
    }
    else if ((game_entered != 0u) && (off == 0u) && (s_cmd_off_prev == 1u) &&
        (s_screen_manual == 0u))
    {
      s_cmd_active   = 0u;
      s_cmd_tries    = 0u;
      s_cmd_off_prev = off;
      control_diag.game_suppress++;
      UI_PRINTF("[UI] game mode: auto-off cleared, no #S,1\r\n");
    }
    else
    {
      ui_screen_queue_cmd(now, off);
    }
  }
}

/* --------------------------- 状态行 `#H`（2026-12-05） --------------------------- */

/* 向 PC 报面板状态 `#H,<present>,<off>,<auto>`：
 *   present = 消抖后的人在电平（presence_link_level()），
 *   off     = 当前程序控制的息屏（与 `#S` 同向，1 = 要关），
 *   auto    = B5 自动息屏开关（1 = 开），
 *   cause   = 熄灭原因（0 = 亮，1 = B6 手动，2 = 自动无人，3 = PC 熄屏 `!X,0`）。
 *
 * 变化时立即发一次；没有变化就每 UI_STATUS_PERIOD_MS（5 s）心跳一次。
 * **低优先级**：host_link_send_status() 在发送队列忙/CDC 未枚举时直接丢弃本次
 * （host_diag.tx_drop++），这里不重试、不等待，也不占用 `#S`/`#V` 的队列槽位；
 * 被丢弃的状态会在下一次变化或 5 s 心跳时自然补上。
 * 本函数与游戏模式无关——正常模式、游戏模式都照常发。 */
static void ui_status_poll(uint32_t now)
{
  uint8_t present = presence_link_level();
  uint8_t off     = s_screen_off;
  uint8_t auto_on = s_screen_auto_on;
  uint8_t cause   = s_off_cause;
  uint8_t changed = ((s_status_valid == 0u) ||
                     (present != s_status_present) ||
                     (off     != s_status_off) ||
                     (auto_on != s_status_auto) ||
                     (cause   != s_status_cause)) ? 1u : 0u;

  if ((changed == 0u) && ((now - s_status_tick) < UI_STATUS_PERIOD_MS))
  {
    return;
  }

  s_status_valid   = 1u;
  s_status_present = present;
  s_status_off     = off;
  s_status_auto    = auto_on;
  s_status_cause   = cause;
  s_status_tick    = now;
  control_diag.status_sent++;
  (void)host_link_send_status(present, off, auto_on, cause);
}

/* ------------------------------ 旋钮 ------------------------------ */

static void ui_on_bright_rotate(int8_t detents)
{
  int32_t level;

  if (s_mode == UI_BRIGHT_MODE_AUTO)
  {
    /* 自动模式下转旋钮：先切手动，再按这次转动调档 */
    ui_set_mode(UI_BRIGHT_MODE_MANUAL);
    control_diag.mode_switches++;
    UI_PRINTF("[UI] E1 in AUTO -> MANUAL\r\n");
  }

  level = (int32_t)s_level + (int32_t)detents;
  level = (level < (int32_t)UI_DUTY_MIN) ? (int32_t)UI_DUTY_MIN : level;
  level = (level > (int32_t)UI_DUTY_MAX) ? (int32_t)UI_DUTY_MAX : level;

  if ((uint8_t)level != s_level)
  {
    ui_bright_apply((uint8_t)level);
    UI_PRINTF("[UI] bright %ld/%u\r\n", (long)level, (unsigned)UI_DUTY_MAX);
  }
  ui_show_bright();
  ui_diag_push();
}

static void ui_on_vol_rotate(int8_t detents)
{
  int32_t vol;

  vol = (s_vol == HOST_VOL_UNKNOWN) ? 50 : (int32_t)s_vol;
  vol += (int32_t)detents * (int32_t)UI_VOL_STEP;
  s_vol     = ui_clamp_u8(vol, 0u, 100u);
  s_want_vol = s_vol;
  s_want    |= WANT_VOL;
  control_diag.vol = s_vol;

  UI_PRINTF("[UI] vol %u%%\r\n", (unsigned)s_vol);
  ui_show_vol();
}

static void ui_on_dev_rotate(int8_t detents)
{
  int32_t want;

  if (host_state.valid == 0u)
  {
    /* 还没和 PC 同步过：不知道有哪些设备 */
    control_diag.no_sync_count++;
    panel_demo_show(UI_ROW_RAM, "XXXX", UI_TRANSIENT_MS, 0u);
    UI_PRINTF("[UI] E3 no sync -> XXXX\r\n");
    return;
  }

  if (s_dev_count < 2u)
  {
    ui_show_dev();   /* 闪烁当前设备名，不发命令 */
    UI_PRINTF("[UI] E3 %u dev(s), blink\r\n", (unsigned)s_dev_count);
    return;
  }

  want = (int32_t)s_want_dev + (int32_t)detents;
  want = (want > UI_DEV_STEP_SAT) ? UI_DEV_STEP_SAT : want;
  want = (want < -UI_DEV_STEP_SAT) ? -UI_DEV_STEP_SAT : want;

  s_want_dev  = (int8_t)want;
  s_want     |= WANT_DEV;
  UI_PRINTF("[UI] E3 step %+d\r\n", (int)s_want_dev);
}

/* ------------------------------ 对外接口 ------------------------------ */

void control_ui_init(void)
{
  (void)memset((void *)&control_diag, 0, sizeof(control_diag));
  control_diag.magic = UI_MAGIC;

  control_debug_ldr_raw = 0u;

  /* 亮度：上电默认自动，初始档沿用 panel_demo 的当前档（5/16） */
  s_mode         = UI_BRIGHT_MODE_AUTO;
  s_level        = panel_demo_duty();
  s_target       = s_level;
  s_target_tick  = HAL_GetTick();
  s_stable       = 0u;
  s_ever_applied = 0u;
  s_ema          = 0;
  s_ema_valid    = 0u;
  s_auto_tick    = HAL_GetTick();

  /* PC 状态镜像：未知，等快照 */
  s_vol        = HOST_VOL_UNKNOWN;
  s_spk_mute   = 0u;
  s_mic_mute   = 0u;
  s_mic_count  = 0u;
  s_dev_idx    = 0u;
  s_dev_count  = 0u;
  s_dev_name[0] = '\0';
  s_seen_seq   = 0u;
  s_snap_tries = 0u;
  s_snap_tick  = 0u;

  s_want           = 0u;
  s_want_since     = 0u;
  s_want_dev       = 0;
  s_last_send_tick = 0u;
  for (uint8_t i = 0u; i < UI_FAM_COUNT; i++)
  {
    s_pend[i]      = 0u;
    s_pend_tick[i] = 0u;
  }

  /* 息屏：上电"自动开、不灭屏、手动关"。
   * s_cmd_off_prev = 0xFF（未知）保证第一轮 ui_screen_poll() 补发一条 `#S,1`，
   * 把 PC 显示器拉回"亮"——上一次运行可能是手动息屏后被复位/重新烧录的。 */
  s_screen_manual  = 0u;
  s_screen_auto_on = 1u;
  s_screen_off     = 0u;
  s_off_cause      = 0u;
  s_absent_valid   = 0u;
  s_absent_tick    = HAL_GetTick();
  s_panel_valid    = 0u;
  s_panel_off      = 0u;
  s_panel_dp       = 0u;
  s_cmd_active     = 0u;
  s_cmd_off        = 0u;
  s_cmd_off_prev   = 0xFFu;
  s_cmd_tries      = 0u;
  s_cmd_tick       = 0u;
  s_resend_on_sync = 0u;
  s_host_was_valid = 0u;
  s_wake_seen      = 0u;

  /* 游戏模式（`!G`）与状态行 `#H`：上电非游戏模式，`#H` 第一轮必发一次 */
  s_game_seen      = 0u;
  s_status_valid   = 0u;
  s_status_present = 0u;
  s_status_off     = 0u;
  s_status_auto    = 1u;
  s_status_cause   = 0u;
  s_status_tick    = 0u;

  UI_PRINTF("\r\n[BOOT] ctrl: E3=dev E2=vol E1=bright(auto,cap %u); keys B3=mic B1(mid)=spk B2(right)=bright B4=data B5=autoscreen B6=screen\r\n",
            (unsigned)UI_DUTY_MAX);

  ui_apply_sticky();
  ui_diag_push();
}

void control_ui_poll(void)
{
  uint32_t now = HAL_GetTick();
  uint8_t  keys;
  uint8_t  ch;

  /* --- 按钮：B4 仍归 panel_demo（数据类型切换），B1..B3 是本层 ---
   * 2026-11-25 按实物从左到右校准（用户重新接线后实测）：
   *   旋钮：左=E3(设备)  中=E2(音量)  右=E1(亮度)
   *   按钮：左=B3(麦闭麦) 中=B1(PB7)   右=B2(PB6)
   * 所以中间按钮跟音量旋钮一组、右边按钮跟亮度旋钮一组：
   *   B1 -> 扬声器静音（音量域），B2 -> 亮度 AUTO/MANUAL（亮度域）。
   * 引脚名 B1/B2 不改（panel_keys 的位定义），只交换这里的语义。 */
  keys = panel_keys_take_pressed();
  if ((keys & PANEL_KEY_B4) != 0u)
  {
    panel_demo_toggle_data_type();
  }
  if ((keys & PANEL_KEY_B1) != 0u)
  {
    ui_on_spk_key();
  }
  if ((keys & PANEL_KEY_B2) != 0u)
  {
    ui_on_bright_key();
  }
  if ((keys & PANEL_KEY_B3) != 0u)
  {
    ui_on_mic_key();
  }
  /* 独立按钮物理上→下 B6/B5/B4：B6 = 手动息屏开关，B5 = 自动息屏开关。
   * 必须在同一个 panel_keys_take_pressed() 里消费（那个字节取一次就清零）。 */
  if ((keys & PANEL_KEY_B6) != 0u)
  {
    ui_on_screen_key();
  }
  if ((keys & PANEL_KEY_B5) != 0u)
  {
    ui_on_auto_key();
  }

  /* --- 旋钮 --- */
  for (ch = 0u; ch < KNOB_CH_COUNT; ch++)
  {
    int8_t detents = knob_input_take(ch);

    if (detents == 0)
    {
      continue;
    }
    switch (s_func_map[ch])
    {
      case UI_FUNC_BRIGHT:
        ui_on_bright_rotate(detents);
        break;
      case UI_FUNC_VOLUME:
        ui_on_vol_rotate(detents);
        break;
      case UI_FUNC_DEVICE:
        ui_on_dev_rotate(detents);
        break;
      default:
        break;
    }
  }

  ui_auto_bright_poll(now);
  ui_sync_from_host();
  ui_flush_outbox(now);
  ui_echo_timeout_poll(now);
  ui_snapshot_poll(now);
  ui_screen_poll(now, keys & (PANEL_KEY_B5 | PANEL_KEY_B6));  /* 息屏边沿与本地唤醒 */
  ui_screen_outbox(now);    /* `#S` 重试：紧跟在可能入队的 poll 之后，同轮发出 */
  /* `#H` 放在最后：先让 `#S` 抢队列，观测状态永远排在控制命令之后
   * （万一队列还被占着，host_link_send_status() 会自己丢弃，不重试）。 */
  ui_status_poll(now);      /* 变化立即发 / 5 s 心跳 */
}
