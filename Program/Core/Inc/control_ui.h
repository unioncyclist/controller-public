/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    control_ui.h
  * @brief   三个旋钮 + 自带按钮的语义层：亮度/音量/音频输出设备/麦克风静音。
  *
  * 分工：
  *   knob_input  → 旋钮格数；panel_keys → 按钮按下沿；host_link → PC 状态镜像；
  *   **control_ui 决定"做什么"**，panel_demo 只负责"怎么显示"。
  *
  * 三个旋钮的功能映射写在 control_ui.c 的 s_func_map[] 里：PCB 装进壳后旋钮顺序
  * 变了，只改那三行（不必改引脚，也不必改显示代码）。
  *
  * 亮度是本面板自己的 TM1680 PWM（16 档），不经过 PC：
  *   - 上电默认"自动"：PA0 光敏电阻读数 → 线性映射 → 目标档，稳定 3 s 才落档；
  *   - B1 切自动/手动；自动模式下转旋钮会先切到手动再调档；
  *   - 上限 UI_DUTY_MAX 与下限 UI_DUTY_MIN 定义在下面，改上限只需改一行重烧。
  *
  * 音量/静音/设备/麦克风都要 PC 侧桥接执行，MCU 只发命令并显示乐观值，
  * 500 ms 内没等到回显就在对应行显示 XXXX 两秒（详见 Program/README.md）。
 *
 * 息屏（2026-11-25）：B6 手动息屏开关（面板整屏灭 + 发 `#S,0` 关 PC 显示器），
 * B5 自动息屏开关（上电默认开：有人立即亮、无人持续 >= `!T` 下发的延时才熄灭）。
 * 手动优先：手动期间自动逻辑暂停，恢复后重新计时。状态点 DP 由本层算好
 * （PANEL_DP_CPU_TEMP/GPU_TEMP/VRAM）交给 panel_demo_set_screen()。
 *
 * 游戏模式（2026-12-05）：PC 发 `!G,1` 时暂停自动息屏计时/关屏、不再产生自动 `#S`、
 * 面板保持点亮、抑制 HID 鼠标唤醒（B6 手动息屏仍有效）；`!G,0` 恢复原逻辑。
 * 同时每 5 s（或状态变化时）向 PC 发 `#H,<present>,<off>,<auto>` 状态行。
  * 两者都**待烧录联调**，没有实机验证（详见 Program/README.md）。
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __CONTROL_UI_H
#define __CONTROL_UI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* ---------------------------- 叠加显示行编号 ---------------------------- */
/* panel_demo_show() / panel_demo_set_sticky() 的 row 参数 */
#define UI_ROW_VRAM 0u   /* 模块 0 第 3 行（单元 05 06，物理右下）：亮度 / 音量 / 扬声器静音 */
#define UI_ROW_RAM  1u   /* 模块 1 第 3 行（单元 11 12，物理左下）：设备名 / 麦克风静音 */

/* ------------------------------ 亮度参数 -------------------------------- */
/* 亮度上限：TM1680 只有 16 档（1/16..16/16）。当前取 10 档（10/16 = 62.5%）作为
 * 上限——5/16 以上的供电纹波/掉压/发热在 AGENTS.md 里仍是"未实测"。
 * 想改上限就改这一行并重新烧录（不做运行期下发）。 */
#define UI_DUTY_MAX        10u
#define UI_DUTY_MIN        1u    /* 最暗档（不灭屏） */
#define UI_DUTY_BOOT       5u    /* 上电初始档（沿用已验证的 5/16），自动模式会接管 */

/* --------------------------------- 其它 --------------------------------- */
#define UI_VOL_STEP        2u      /* 音量旋钮一格 = 2% */
#define UI_BRIGHT_MODE_AUTO   0u
#define UI_BRIGHT_MODE_MANUAL 1u

/* ------------------------------- 息屏联动 ------------------------------- */
/* 自动息屏延时缺省值：上位机启动时用 `!T,<ms>` 下发（1000..600000 有效），
 * 没下发/越界时用这个（10 s）。产品规则：有人立即亮；无人持续 >= 延时才熄灭。
 * 手动息屏（B6）期间自动逻辑暂停，恢复后重新计时。 */
#define UI_SCREEN_OFF_MS_DEFAULT 10000u

/* SWD 调试钩子：写非 0 值 = 用假的环境光读数（0 = 用真实 PA0 读数）。
 * 没有硬件或想验证映射曲线时，用 ST-Link 写这个变量。 */
extern volatile uint32_t control_debug_ldr_raw;

/* SWD 诊断块（小端）：arm-none-eabi-nm Debug/测试.elf | grep control_diag */
typedef struct
{
  uint32_t magic;           /* 0x49544355，字节 'U' 'C' 'T' 'I' */
  uint32_t bright_mode;     /* 0 = 自动，1 = 手动 */
  uint32_t bright_level;    /* 当前 PWM 档 0..15 */
  uint32_t bright_target;   /* 自动模式算出的目标档 */
  uint32_t auto_apply;      /* 自动模式落档次数 */
  uint32_t mode_switches;   /* 自动/手动切换次数（含旋转触发的切换） */
  uint32_t ldr_raw;         /* 最近一次参与映射的原始读数（已钳位前） */
  uint32_t ldr_ema;         /* 平滑后的读数 */
  uint32_t vol;             /* 音量镜像，0..100，0xFF = 未知 */
  uint32_t spk_mute;        /* 扬声器静音镜像 */
  uint32_t mic_mute;        /* 麦克风静音镜像 */
  uint32_t mic_count;       /* PC 报的已被静音录音端点数 */
  uint32_t dev_idx;         /* 当前输出设备序号 */
  uint32_t dev_count;       /* 可切换输出设备总数 */
  char     dev_name[8];     /* 四位短名（补空格），保持 4 字节对齐 */
  uint32_t cmd_vol;         /* 发出过的音量命令数 */
  uint32_t cmd_spk;         /* 扬声器静音命令数 */
  uint32_t cmd_mic;         /* 麦克风静音命令数 */
  uint32_t cmd_dev;         /* 设备切换命令数 */
  uint32_t echo_timeout;    /* 回显超时（显示 XXXX）次数 */
  uint32_t transient_count; /* 弹出瞬时显示的次数 */
  uint32_t blink_count;     /* 设备不可切换而闪烁的次数 */
  uint32_t no_sync_count;   /* 还没收到过 PC 状态就操作设备的次数 */
  uint32_t state_sync;      /* 收到 PC 状态更新的次数 */
  /* --- 2026-11-25 息屏（B6 手动 / B5 自动 / 人在联动），只追加，旧偏移不变 --- */
  uint32_t screen_manual;   /* 1 = 手动息屏处于"关屏"状态（B6 按下后） */
  uint32_t screen_auto_on;  /* 1 = 自动息屏开关处于"开启"（B5，上电默认 1） */
  uint32_t screen_auto_off; /* 自动逻辑触发熄灭的次数（手动造成的熄灭不计） */
  uint32_t screen_off_count;/* 程序控制熄灭的总次数（手动 + 自动） */
  uint32_t screen_cmd_ok;   /* `#S` 命令成功交给发送队列的次数 */
  uint32_t screen_cmd_fail; /* `#S` 重试满 20 次仍发不出去、放弃的次数 */
  uint32_t screen_off_ms;   /* 本次实际采用的自动息屏延时（ms，含缺省回退） */
  uint32_t screen_wake;     /* PC 电源通知报"显示器被外部唤醒"、面板被恢复的次数 */
  /* --- 2026-12-05 游戏模式 `!G` 与状态行 `#H`，只追加，旧偏移不变 --- */
  uint32_t game_mode;       /* 1 = 游戏模式生效（`!G,1`）：暂停自动息屏与自动 #S、抑制 HID 唤醒 */
  uint32_t game_enter;      /* 进入游戏模式的次数 */
  uint32_t game_exit;       /* 退出游戏模式的次数 */
  uint32_t game_suppress;   /* 进入游戏模式时"自动息屏 → 面板亮起但不发 #S,1"的次数 */
  uint32_t status_sent;     /* 生成 `#H` 的次数（变化立即发 + 5 s 心跳；含被队列丢弃的） */
} control_ui_diag_t;

extern volatile control_ui_diag_t control_diag;

/* 初始化：上电默认自动亮度、音量/设备未知、把面板亮度落到底层的初始档。 */
void control_ui_init(void);

/* 主循环轮询：按键/旋钮 → 语义 → 命令发送、回显超时、自动亮度、状态同步。 */
void control_ui_poll(void);

#ifdef __cplusplus
}
#endif

#endif /* __CONTROL_UI_H */
