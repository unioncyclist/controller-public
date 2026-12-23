/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    host_link.h
  * @brief   MCU ↔ PC 控制链路：往 PC 发 `#` 命令，解析 PC 回来的 `!` 状态行。
  *
  * 与 perf_link 共用同一条 USB CDC 流（COM 口独占，PC 端只能有一个进程）：
  *   - PC → MCU：`$CT,CU,...` 性能帧（perf_link 解析，本文件不碰）；
  *              `!` 开头的状态/回执行（perf_link 的行切分器转交给本文件）；
  *   - MCU → PC：`#` 开头的命令行，由本文件的 1 深发送队列发出
  *              （CDC 忙就留着下次重试，不丢；同时镜像到 USART3 方便看日志）。
  *
  * 协议（ASCII 一行，`\r\n` 结尾；完整说明见 Program/README.md）：
  *
  *   MCU → PC
  *     #P                请求全量快照
  *     #V,<0-100>        设置主音量（绝对值）
  *     #M,<0|1>          扬声器静音
  *     #Q,<0|1>          全部输入麦克风静音/取消
  *     #D,<±n>           默认输出设备前进(+)/后退(-) n 个（1..9）
  *     #S,<0|1>          显示器电源：**1 = 开屏，0 = 关屏**（与 #M 的 1=静音方向相反，
  *                       报文里显式写"1 = 开"）；PC 侧用 DPMS 执行，幂等、无回执
  *     #H,<p>,<o>,<a>,<c> 面板状态：p = 消抖后的人在（1 = 有人）；o = 程序控制的息屏
  *                       （与 #S 同向，1 = 要关）；a = B5 自动息屏开关（1 = 开）；
 *                       c = 熄灭原因（0 = 亮，1 = B6 手动，2 = 自动无人，3 = PC 熄屏）。
  *                       变化立即发、无变化 5 s 心跳；**低优先级**：发送队列忙就丢弃
  *
  *   PC → MCU
  *     !S,<vol>,<spk>,<idx>,<cnt>,<name4>,<mic>,<miccnt>   全量快照
  *     !V,<vol>,<spk>                                      音量 + 扬声器静音
  *     !Q,<0|1>,<miccnt>                                   麦克风静音 + 端点数
  *     !D,<idx>,<cnt>,<name4>                              当前输出设备
  *     !T,<ms>                                            自动息屏延时（1000..600000）
  *     !W,<0|1>                                           显示器被外部唤醒（1 = 电源通知检测到
  *                                                        display-on）；MCU 收到后解除息屏、
  *                                                        面板恢复显示，不再反向发 #S,1
  *     !E,<V|M|Q|D>,<code>                                 失败回执
 *     !X,<0|1>                                           显示器电源状态（2026-12-05，状态行、
 *                                                        幂等、不进快照）：0 = 显示器已熄灭
 *                                                        （Windows 自己熄屏/锁屏超时，或 PC 确认
 *                                                        关屏），MCU 让面板整屏黑但**不发 #S**，
 *                                                        避免"PC 关屏 → 面板发 #S → PC 再关屏"；
 *                                                        1 = 显示器亮，解除该状态并恢复面板。
  *     !G,<0|1>                                            游戏模式：1 = 进入（暂停自动息屏、
  *                                                         不再产生自动 #S、抑制 HID 鼠标唤醒），
  *                                                         0 = 退出（按当前人在/手动状态立即重评）
  *
  * 坏行只累加 lines_bad，不改变 host_state。
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __HOST_LINK_H
#define __HOST_LINK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define HOST_LINK_MAGIC   0x4C545348u   /* 'H' 'S' 'T' 'L' */
#define HOST_VOL_UNKNOWN  0xFFu
#define HOST_DEV_NAME_LEN 4u

/* 自动息屏延时（`!T,<ms>`）的合法范围；超出按坏行处理（lines_bad++），
 * 由 control_ui 退回 UI_SCREEN_OFF_MS_DEFAULT。 */
#define HOST_SCREEN_OFF_MS_MIN   1000u
#define HOST_SCREEN_OFF_MS_MAX 600000u

/* PC 侧状态镜像：MCU 自己读不到 Windows 的音量/设备，只能靠 PC 回显。
 * 上层（control_ui）按 seq 变化判断"有新状态"。 */
typedef struct
{
  uint8_t  valid;                       /* 1 = 至少收到过一帧有效状态 */
  uint8_t  vol;                         /* 0..100，HOST_VOL_UNKNOWN = 未知 */
  uint8_t  spk_mute;                    /* 1 = 扬声器静音 */
  uint8_t  mic_mute;                    /* 1 = 输入麦克风静音 */
  uint8_t  mic_count;                   /* 当前被静音的录音端点数 */
  uint8_t  dev_idx;                     /* 当前默认输出设备序号 0..cnt-1 */
  uint8_t  dev_count;                   /* 可切换的输出设备总数 */
  char     dev_name[HOST_DEV_NAME_LEN + 1u];  /* 四位短名，PC 给，可能补空格 */
  uint8_t  last_kind;                   /* 最近一帧的类型字符：'S'/'V'/'Q'/'D' */
  uint32_t seq;                         /* 每次有效状态 +1 */
  /* --- 2026-11-25 追加在末尾（旧字段相对偏移不变）：自动息屏延时配置 ---
   * 由 `!T,<ms>` 单独提交（不属于 `!S` 快照，快照提交时天然保留），
   * 0 / 越界 = 还没被上位机下发，control_ui 用 UI_SCREEN_OFF_MS_DEFAULT。 */
  uint32_t screen_off_ms;               /* 自动息屏延时（ms），合法 1000..600000 */
  /* --- 2026-11-25 追加：显示器被外部唤醒事件（`!W,1`，电源通知检测） ---
   * 不参与快照提交（valid/seq 不变），只累加序号；control_ui 按变化解除手动/自动息屏。 */
  uint32_t display_wake_seq;            /* PC 报"显示器被外部唤醒"的次数 */
  /* --- 2026-12-05 追加：PC 显示器电源状态（`!X,<0|1>`，状态行、幂等） ---
   * 0 = 显示器亮（或还没收到过），1 = 显示器已熄灭（Windows 自己熄屏或 PC 确认关屏）。
   * 只由 `!X` 写，不进快照（解析返回 2）；control_ui 用它决定面板是否跟随熄屏。 */
  uint8_t  display_off;                 /* 1 = PC 报告显示器已熄灭 */
} host_state_t;

/* SWD 诊断块（小端）：arm-none-eabi-nm Debug/测试.elf | grep host_diag */
typedef struct
{
  uint32_t magic;            /* 0x4C545348 */
  uint32_t lines_ok;         /* 解析成功的 ! 行数 */
  uint32_t lines_bad;        /* 格式/范围错误的 ! 行数 */
  uint32_t unknown_kind;     /* 认不出的 ! 类型 */
  uint32_t nack;             /* 收到 !E 的次数 */
  uint32_t tx_queued;        /* 排队的命令行数 */
  uint32_t tx_sent;          /* 成功交给 CDC 的行数 */
  uint32_t tx_busy;          /* CDC 忙而延后发送的次数（会重试，不是丢弃） */
  uint32_t tx_reject;        /* 上一条还没发出时又来新命令的次数（上层稍后重试） */
  uint32_t bytes_rx;         /* 从 PC 收到的字节数 */
  uint32_t last_rx_tick;     /* 最近一次有效 ! 状态的 tick */
  uint32_t snapshot_sent;    /* 发出 #P 的次数（调试用） */
  /* --- 2026-12-05 游戏模式 `!G` 与状态行 `#H`，只追加，旧偏移不变 --- */
  uint32_t tx_low;           /* 低优先级 `#H` 成功入队的行数 */
  uint32_t tx_drop;          /* 低优先级 `#H` 因队列忙/CDC 未就绪而丢弃的次数 */
  uint32_t game_on;          /* 收到 `!G,1`（进入游戏模式）的次数 */
  uint32_t game_off;         /* 收到 `!G,0`（退出游戏模式）的次数 */
  /* --- 2026-12-05 追加：`!X` 显示器电源状态，只追加，旧偏移不变 --- */
  uint32_t disp_off;         /* 收到 `!X,0`（显示器已熄灭）的次数 */
  uint32_t disp_on;          /* 收到 `!X,1`（显示器亮）的次数 */
  uint32_t disp_clear;       /* 本地按键清掉 `!X,0` 锁存的次数 */
} host_link_diag_t;

extern volatile host_state_t    host_state;
extern volatile host_link_diag_t host_diag;

/* 清零状态与队列。 */
void host_link_init(void);

/* 主循环轮询：把队列里的命令行发出去（CDC 忙则下次再试）。 */
void host_link_poll(void);

/* 排队一行命令（不带 `\r\n`）。返回 1 = 已接收（可能已发出），
 * 0 = 上一条还没发出去，上层稍后重试（不要覆盖，避免丢命令）。 */
uint8_t host_link_send_cmd(const char *line);

/* 便捷封装 */
uint8_t host_link_send_vol(uint8_t vol);
uint8_t host_link_send_spk(uint8_t mute);
uint8_t host_link_send_mic(uint8_t mute);
uint8_t host_link_send_dev(int8_t steps);
/* 显示器电源（PC 侧 DPMS 执行，无回执）：off = 1 → 发 `#S,0` 关屏；off = 0 → 发
 * `#S,1` 开屏。返回 1 = 已入队（可能已发出），0 = 上一条还卡在队列里，上层稍后重试。 */
uint8_t host_link_send_screen(uint8_t off);
void    host_link_request_snapshot(void);

/* 面板状态行 `#H,<present>,<off>,<auto>,<cause>`（2026-12-05）：present = 消抖后的人在
 * （1 = 有人），off = 程序控制的息屏（与 `#S` 同向，1 = 要关），auto = B5 自动开关，
 * cause = 熄灭原因（0 = 亮，1 = B6 手动，2 = 自动无人，3 = PC 熄屏）。
 *
 * **低优先级**：这是纯观测状态，不值得占用唯一的命令行槽位。发送队列忙（上一条还没
 * 发出）或 CDC 还没枚举时**直接丢弃本次**，不重试、不阻塞 `#S`/`#V` 等命令；
 * 丢弃次数记在 host_diag.tx_drop。返回 1 = 已处理（可能已发出，也可能已被丢弃），
 * 调用方不需要（也不应该）重试。 */
uint8_t host_link_send_status(uint8_t present, uint8_t off, uint8_t auto_on, uint8_t cause);

/* 游戏模式（`!G,1`）查询：1 = 游戏模式生效。解析在 host_link_parse_line()，
 * 语义（暂停自动息屏、抑制 HID 唤醒）由 control_ui 决定。 */
uint8_t host_link_game_mode(void);

/* PC 显示器电源状态（`!X,<0|1>`）查询：1 = PC 报告显示器已熄灭。
 * 由 `!X` 解析写入，语义（面板整屏黑但不发 `#S`）由 control_ui 决定。 */
uint8_t host_link_display_off(void);

/* 本地按键（B6/B5）显式要"亮"时清掉 `!X,0` 的锁存：否则 off 被外部状态钉在 1，
 * 屏幕黑着时按 B6 会看起来完全失灵。只清这个状态位，不会向 PC 发任何命令。 */
void host_link_clear_display_off(void);

/* perf_link 的行切分器把 `!` 开头的完整行转交给这里解析。 */
void host_link_parse_line(const char *line);

/* 距离最近一次有效 ! 状态的毫秒数；从未收到返回 0xFFFFFFFF。 */
uint32_t host_link_age_ms(void);

#ifdef __cplusplus
}
#endif

#endif /* __HOST_LINK_H */
