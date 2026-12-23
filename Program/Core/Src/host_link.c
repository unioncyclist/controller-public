/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    host_link.c
  * @brief   MCU ↔ PC 控制链路：`#` 命令发送 + `!` 状态行解析。
  *
  * 发送：一个 1 深的命令行队列。CDC 没枚举/上一包没发完就留着下次 host_link_poll()
  *       再试，绝不丢弃；同时镜像一份到 USART3，串口日志里能看到发出去的命令。
  *       例外是低优先级的 `#H`（面板状态，2026-12-05）：队列忙就丢弃，不重试。
  * 接收：perf_link 的行切分器把 `!` 开头的整行转进来，这里校验字段与范围后
  *       更新 host_state（音量/静音/设备/麦克风），坏行只累加 lines_bad。
  *       `!G,<0|1>` 只切内部游戏模式开关（host_link_game_mode()），不进快照。
 *       `!X,<0|1>` 只记显示器电源状态（host_link_display_off()），不进快照。
  *
  * 本文件不碰 HID/音频，也不做重试节奏控制——超时与重试由 control_ui 决定。
  ******************************************************************************
  */
/* USER CODE END Header */

#include "host_link.h"
#include "main.h"
#include "usb_device.h"
#include "usbd_cdc_if.h"

#include <string.h>

/* 命令行最大长度：最长的 `!S,...` 回执由 PC 发、不在这里拼；本文件只发 `#` 行 */
#define HOST_TX_MAX        40u
#define HOST_MAX_DEVICES   32u

volatile host_state_t     host_state;
volatile host_link_diag_t host_diag;

static char    s_tx[HOST_TX_MAX];
static uint8_t s_tx_len;
static uint8_t s_tx_pending;
static uint8_t s_game_mode;   /* 1 = 游戏模式（`!G,1`）；语义由 control_ui 消费 */

/* 在 main.c 里定义的外设句柄 */
extern UART_HandleTypeDef   huart3;
extern USBD_HandleTypeDef   hUsbDeviceFS;

/* ------------------------------ 发送 ------------------------------ */

/* USB CDC 是否已枚举（未枚举/拔线时调 CDC_Transmit_FS 会访问空指针） */
static uint8_t host_cdc_ready(void)
{
  return ((hUsbDeviceFS.pClassData != NULL) &&
          (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED)) ? 1u : 0u;
}

/* 数字 → 十进制字符串，返回写入的字符数（1..3 位） */
static uint8_t host_put_uint(char *dst, uint32_t v)
{
  char tmp[4];
  uint8_t n = 0u;
  uint8_t i;

  do
  {
    tmp[n] = (char)('0' + (v % 10u));
    v /= 10u;
    n++;
  } while ((v != 0u) && (n < 3u));

  for (i = 0u; i < n; i++)
  {
    dst[i] = tmp[n - 1u - i];
  }
  return n;
}

/* 把队列里的命令行发出去（CDC）。CDC 忙则原样留着，下次主循环再试。
 * USART3 的日志镜像在排队时就已经写过了，所以没插 USB 也能从串口看到命令。 */
void host_link_poll(void)
{
  if (s_tx_pending == 0u)
  {
    return;
  }
  if (host_cdc_ready() == 0u)
  {
    return;
  }

  if (CDC_Transmit_FS((uint8_t *)s_tx, (uint16_t)s_tx_len) == USBD_OK)
  {
    s_tx_pending = 0u;
    s_tx_len     = 0u;
    host_diag.tx_sent++;
  }
  else
  {
    host_diag.tx_busy++;
  }
}

/* 命令行入队的公共实现（2026-12-05 从 host_link_send_cmd 抽出）。
 *
 * low_prio = 0：既有命令（#V/#M/#Q/#D/#S/#P），行为完全不变——上一条还卡在
 *              队列里就返回 0，让上层稍后用最新值重试；CDC 未枚举时也照样入队，
 *              等枚举后由 host_link_poll() 发出（`#S` 依赖这个语义）。
 * low_prio = 1：只给 `#H` 用——队列忙或 CDC 没枚举就**直接丢弃本次**，
 *              不重试、不占槽位，保证它永远挡不住 `#S`/`#V`。 */
static uint8_t host_send_line(const char *line, uint8_t low_prio)
{
  uint8_t len = 0u;

  if ((line == NULL) || (line[0] == '\0'))
  {
    return 0u;
  }
  if ((low_prio != 0u) && ((s_tx_pending != 0u) || (host_cdc_ready() == 0u)))
  {
    host_diag.tx_drop++;
    return 1u;   /* 已处理（丢弃）：调用方不重试 */
  }
  if (s_tx_pending != 0u)
  {
    host_diag.tx_reject++;
    return 0u;   /* 上一条还没发出去：上层稍后用最新值重试 */
  }

  /* 行尾统一补 \r\n：PC 侧按行解析；USART3 日志也因此一行一条 */
  while ((line[len] != '\0') && (len < (HOST_TX_MAX - 3u)))
  {
    s_tx[len] = line[len];
    len++;
  }
  s_tx[len++]   = '\r';
  s_tx[len++]   = '\n';
  s_tx[len]     = '\0';
  s_tx_len      = len;
  s_tx_pending  = 1u;
  host_diag.tx_queued++;
  if (low_prio != 0u)
  {
    host_diag.tx_low++;
  }

  /* 先镜像到 USART3：没插 USB（CDC 未枚举）时串口日志里也能看到要发的命令 */
  (void)HAL_UART_Transmit(&huart3, (uint8_t *)s_tx, (uint16_t)s_tx_len, 20u);

  host_link_poll();   /* 能立刻发就立刻发，减少一轮延迟 */
  return 1u;
}

uint8_t host_link_send_cmd(const char *line)
{
  return host_send_line(line, 0u);
}

uint8_t host_link_send_vol(uint8_t vol)
{
  char line[8];
  uint8_t n = 0u;

  if (vol > 100u)
  {
    vol = 100u;
  }
  line[n++] = '#';
  line[n++] = 'V';
  line[n++] = ',';
  n = (uint8_t)(n + host_put_uint(&line[n], (uint32_t)vol));
  line[n] = '\0';
  return host_link_send_cmd(line);
}

uint8_t host_link_send_spk(uint8_t mute)
{
  char line[6];
  uint8_t n = 0u;

  line[n++] = '#';
  line[n++] = 'M';
  line[n++] = ',';
  line[n++] = (mute != 0u) ? '1' : '0';
  line[n]   = '\0';
  return host_link_send_cmd(line);
}

uint8_t host_link_send_mic(uint8_t mute)
{
  char line[6];
  uint8_t n = 0u;

  line[n++] = '#';
  line[n++] = 'Q';
  line[n++] = ',';
  line[n++] = (mute != 0u) ? '1' : '0';
  line[n]   = '\0';
  return host_link_send_cmd(line);
}

uint8_t host_link_send_dev(int8_t steps)
{
  char line[8];
  uint8_t n = 0u;
  uint32_t mag;

  if (steps == 0)
  {
    return 1u;
  }
  mag = (steps > 0) ? (uint32_t)steps : (uint32_t)(-(int32_t)steps);
  if (mag > 9u)
  {
    mag = 9u;
  }

  line[n++] = '#';
  line[n++] = 'D';
  line[n++] = ',';
  line[n++] = (steps > 0) ? '+' : '-';
  n = (uint8_t)(n + host_put_uint(&line[n], mag));
  line[n] = '\0';
  return host_link_send_cmd(line);
}

/* 显示器电源：off = 1 → `#S,0`（关屏）；off = 0 → `#S,1`（开屏）。
 * 报文里 1 = 开，和 #M 的 1 = 静音方向相反，所以函数参数用 off、报文值取反，
 * 调用方只要说"我要关/我要开"就不会看错。 */
uint8_t host_link_send_screen(uint8_t off)
{
  char line[6];
  uint8_t n = 0u;

  line[n++] = '#';
  line[n++] = 'S';
  line[n++] = ',';
  line[n++] = (off != 0u) ? '0' : '1';
  line[n]   = '\0';
  return host_link_send_cmd(line);
}

/* 面板状态行 `#H,<present>,<off>,<auto>,<cause>`（2026-12-05）。
 * 低优先级：队列忙就丢弃（见 host_send_line），不重试、不影响 `#S`/`#V`。 */
uint8_t host_link_send_status(uint8_t present, uint8_t off, uint8_t auto_on, uint8_t cause)
{
  char line[16];
  uint8_t n = 0u;

  line[n++] = '#';
  line[n++] = 'H';
  line[n++] = ',';
  line[n++] = (present != 0u) ? '1' : '0';
  line[n++] = ',';
  line[n++] = (off != 0u) ? '1' : '0';
  line[n++] = ',';
  line[n++] = (auto_on != 0u) ? '1' : '0';
  line[n++] = ',';
  line[n++] = (char)('0' + ((cause > 3u) ? 3u : cause));
  line[n]   = '\0';
  return host_send_line(line, 1u);
}

void host_link_request_snapshot(void)
{
  host_diag.snapshot_sent++;
  (void)host_link_send_cmd("#P");
}

/* ------------------------------ 接收 ------------------------------ */

/* 解析 1..3 位十进制数；成功返回 1 并把指针推到数字之后 */
static uint8_t hl_uint(const char **pp, uint32_t *out)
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

/* 期望一个 ',' 并跳过 */
static uint8_t hl_sep(const char **pp)
{
  const char *p = *pp;

  if (*p != ',')
  {
    return 0u;
  }
  *pp = p + 1;
  return 1u;
}

/* 读 1..4 个可打印字符作为四位短名（遇到 ',' 或行尾结束），不足补空格 */
static uint8_t hl_name(const char **pp, char out[HOST_DEV_NAME_LEN + 1u])
{
  const char *p = *pp;
  uint8_t n = 0u;
  uint8_t i;

  while ((n < HOST_DEV_NAME_LEN) && (*p != ',') && (*p != '\0'))
  {
    if ((*p < 0x20) || (*p > 0x7E))
    {
      return 0u;
    }
    out[n] = *p;
    p++;
    n++;
  }
  if (n == 0u)
  {
    return 0u;
  }
  for (i = n; i < HOST_DEV_NAME_LEN; i++)
  {
    out[i] = ' ';
  }
  out[HOST_DEV_NAME_LEN] = '\0';

  *pp = p;
  return 1u;
}

/* 收尾：必须正好到行尾 */
static uint8_t hl_end(const char *p)
{
  return (*p == '\0') ? 1u : 0u;
}

/* 解析 1..6 位十进制数：`!T,<ms>` 最大 600000，比 hl_uint() 的 3 位宽，
 * 所以延时字段单独用这一份（音量/序号仍走 hl_uint，不扩大既有校验范围）。 */
static uint8_t hl_uint6(const char **pp, uint32_t *out)
{
  const char *p = *pp;
  uint32_t v = 0u;
  uint8_t n = 0u;

  while ((*p >= '0') && (*p <= '9'))
  {
    if (n >= 6u)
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

/* !S,<vol>,<spk>,<idx>,<cnt>,<name4>,<mic>,<miccnt> */
static uint8_t host_parse_snapshot(const char *p, host_state_t *st)
{
  uint32_t vol, spk, idx, cnt, mic, miccnt;
  char name[HOST_DEV_NAME_LEN + 1u];

  if ((hl_sep(&p) == 0u) ||
      (hl_uint(&p, &vol) == 0u) || (hl_sep(&p) == 0u) ||
      (hl_uint(&p, &spk) == 0u) || (hl_sep(&p) == 0u) ||
      (hl_uint(&p, &idx) == 0u) || (hl_sep(&p) == 0u) ||
      (hl_uint(&p, &cnt) == 0u) || (hl_sep(&p) == 0u) ||
      (hl_name(&p, name) == 0u) || (hl_sep(&p) == 0u) ||
      (hl_uint(&p, &mic) == 0u) || (hl_sep(&p) == 0u) ||
      (hl_uint(&p, &miccnt) == 0u) || (hl_end(p) == 0u))
  {
    return 0u;
  }

  if ((vol > 100u) || (spk > 1u) || (mic > 1u) ||
      (cnt == 0u) || (cnt > HOST_MAX_DEVICES) || (idx >= cnt) ||
      (miccnt > HOST_MAX_DEVICES))
  {
    return 0u;
  }

  st->vol       = (uint8_t)vol;
  st->spk_mute  = (uint8_t)spk;
  st->dev_idx   = (uint8_t)idx;
  st->dev_count = (uint8_t)cnt;
  (void)memcpy((void *)st->dev_name, name, sizeof(name));
  st->mic_mute  = (uint8_t)mic;
  st->mic_count = (uint8_t)miccnt;
  return 1u;
}

/* !V,<vol>,<spk> */
static uint8_t host_parse_vol(const char *p, host_state_t *st)
{
  uint32_t vol, spk;

  if ((hl_sep(&p) == 0u) || (hl_uint(&p, &vol) == 0u) ||
      (hl_sep(&p) == 0u) || (hl_uint(&p, &spk) == 0u) ||
      (hl_end(p) == 0u))
  {
    return 0u;
  }
  if ((vol > 100u) || (spk > 1u))
  {
    return 0u;
  }

  st->vol      = (uint8_t)vol;
  st->spk_mute = (uint8_t)spk;
  return 1u;
}

/* !Q,<0|1>,<miccnt> */
static uint8_t host_parse_mic(const char *p, host_state_t *st)
{
  uint32_t mic, miccnt;

  if ((hl_sep(&p) == 0u) || (hl_uint(&p, &mic) == 0u) ||
      (hl_sep(&p) == 0u) || (hl_uint(&p, &miccnt) == 0u) ||
      (hl_end(p) == 0u))
  {
    return 0u;
  }
  if ((mic > 1u) || (miccnt > HOST_MAX_DEVICES))
  {
    return 0u;
  }

  st->mic_mute  = (uint8_t)mic;
  st->mic_count = (uint8_t)miccnt;
  return 1u;
}

/* !D,<idx>,<cnt>,<name4> */
static uint8_t host_parse_dev(const char *p, host_state_t *st)
{
  uint32_t idx, cnt;
  char name[HOST_DEV_NAME_LEN + 1u];

  if ((hl_sep(&p) == 0u) || (hl_uint(&p, &idx) == 0u) ||
      (hl_sep(&p) == 0u) || (hl_uint(&p, &cnt) == 0u) ||
      (hl_sep(&p) == 0u) || (hl_name(&p, name) == 0u) ||
      (hl_end(p) == 0u))
  {
    return 0u;
  }
  if ((cnt == 0u) || (cnt > HOST_MAX_DEVICES) || (idx >= cnt))
  {
    return 0u;
  }

  st->dev_idx   = (uint8_t)idx;
  st->dev_count = (uint8_t)cnt;
  (void)memcpy((void *)st->dev_name, name, sizeof(name));
  return 1u;
}

/* !T,<ms>：自动息屏延时配置（1000..600000 ms）。
 *
 * 这是"配置"而不是"状态快照"，所以**不走**下面 ok==1 的整体提交路径：直接把
 * 这一个字段写进 host_state，返回 2（合法但不改状态）。理由：桥接启动时会先发
 * `!T`，如果它把 host_state.valid 置 1、seq+1，control_ui 的 ui_sync_from_host()
 * 会在真正的 `!S` 到达前把音量/静音镜像刷成 0，面板会闪一下错误的 MUTE/音量。
 * `!S` 快照的提交是把 st（本行开始时的拷贝）整体写回，screen_off_ms 天然保留。 */
static uint8_t host_parse_time(const char *p)
{
  uint32_t ms;

  if ((hl_sep(&p) == 0u) || (hl_uint6(&p, &ms) == 0u) || (hl_end(p) == 0u))
  {
    return 0u;
  }
  if ((ms < HOST_SCREEN_OFF_MS_MIN) || (ms > HOST_SCREEN_OFF_MS_MAX))
  {
    return 0u;
  }

  host_state.screen_off_ms = ms;
  return 2u;   /* 2 = 合法，但没有快照状态要提交 */
}

/* !W,<0|1>：PC 侧用 Windows 电源通知（GUID_CONSOLE_DISPLAY_STATE）检测到显示器被
 * 外部唤醒（鼠标/键盘等任何方式，不用输入钩子）。1 = 发生一次唤醒事件；0 保留不用。
 * 不提交快照状态（valid/seq 不变），只累加序号；control_ui 按序号变化解除息屏。 */
static uint8_t host_parse_wake(const char *p)
{
  uint32_t ev;

  if ((hl_sep(&p) == 0u) || (hl_uint(&p, &ev) == 0u) || (hl_end(p) == 0u) || (ev > 1u))
  {
    return 0u;
  }

  if (ev != 0u)
  {
    host_state.display_wake_seq++;
    /* 被唤醒 = 显示器已经是亮的：顺手清掉 `!X,0` 留下的状态，避免只发 `!W,1` 的
     * 上位机把面板留在黑屏。 */
    host_state.display_off = 0u;
  }
  return 2u;   /* 2 = 合法，但没有快照状态要提交 */
}

/* !X,<0|1>：PC 显示器电源状态（2026-12-05，状态行、幂等）。
 *
 * 0 = 显示器已熄灭（Windows 自己熄屏/锁屏超时，或 PC 确认关屏）：control_ui 让面板整屏
 *     黑，但**不发** `#S`——显示器电源是 PC 在自己管，面板不能反向发命令，否则会形成
 *     "PC 关屏 → 面板发 #S,0 → PC 再关屏" 的回环。
 * 1 = 显示器亮：解除该状态并恢复面板。
 *
 * 和 `!T`/`!W`/`!G` 一样**不属于快照状态**（valid/seq/last_kind 都不动，返回 2）；
 * 非法值（不是 0/1、格式错）返回 0 → lines_bad++ 且状态不变。 */
static uint8_t host_parse_display(const char *p)
{
  uint32_t on;

  if ((hl_sep(&p) == 0u) || (hl_uint(&p, &on) == 0u) || (hl_end(p) == 0u) || (on > 1u))
  {
    return 0u;
  }

  if (on == 0u)
  {
    if (host_state.display_off == 0u)
    {
      host_diag.disp_off++;
    }
    host_state.display_off = 1u;
  }
  else
  {
    if (host_state.display_off != 0u)
    {
      host_diag.disp_on++;
    }
    host_state.display_off = 0u;
  }
  return 2u;   /* 2 = 合法，但没有快照状态要提交 */
}

/* !G,<0|1>：游戏模式（2026-12-05）。
 *
 * 1 = 进入：control_ui 暂停自动息屏计时与关屏、不再产生自动 `#S`、面板保持点亮、
 *            抑制 HID 鼠标唤醒；0 = 退出：恢复原有逻辑并按当前人在/手动状态立即重评。
 * 和 `!T`/`!W` 一样**不属于快照状态**（valid/seq/last_kind 都不动，返回 2），
 * 只切一个内部开关；非法值（不是 0/1、格式错）返回 0 → lines_bad++ 且状态不变。 */
static uint8_t host_parse_game(const char *p)
{
  uint32_t on;

  if ((hl_sep(&p) == 0u) || (hl_uint(&p, &on) == 0u) ||
      (hl_end(p) == 0u) || (on > 1u))
  {
    return 0u;
  }

  if (on != 0u)
  {
    if (s_game_mode == 0u)
    {
      host_diag.game_on++;
    }
    s_game_mode = 1u;
  }
  else
  {
    if (s_game_mode != 0u)
    {
      host_diag.game_off++;
    }
    s_game_mode = 0u;
  }
  return 2u;   /* 2 = 合法，但没有快照状态要提交 */
}

uint8_t host_link_game_mode(void)
{
  return s_game_mode;
}

uint8_t host_link_display_off(void)
{
  return host_state.display_off;
}

void host_link_clear_display_off(void)
{
  if (host_state.display_off != 0u)
  {
    host_state.display_off = 0u;
    host_diag.disp_clear++;
  }
}

/* !E,<V|M|Q|D>,<code>：失败回执，只计数不改变状态 */
static uint8_t host_parse_err(const char *p)
{
  uint32_t code;

  if ((hl_sep(&p) == 0u) || ((*p != 'V') && (*p != 'M') && (*p != 'Q') && (*p != 'D')))
  {
    return 0u;
  }
  p++;
  if ((hl_sep(&p) == 0u) || (hl_uint(&p, &code) == 0u) || (hl_end(p) == 0u))
  {
    return 0u;
  }
  (void)code;
  host_diag.nack++;
  return 2u;   /* 2 = 合法但不改状态 */
}

void host_link_parse_line(const char *line)
{
  host_state_t st;
  uint8_t ok;

  if ((line == NULL) || (line[0] != '!') || (line[1] == '\0'))
  {
    host_diag.lines_bad++;
    return;
  }

  host_diag.bytes_rx += (uint32_t)strlen(line);

  /* 在副本上改，整体校验通过后才提交，避免半截状态 */
  (void)memcpy((void *)&st, (const void *)&host_state, sizeof(st));

  switch (line[1])
  {
    case 'S': ok = host_parse_snapshot(line + 2, &st); break;
    case 'V': ok = host_parse_vol(line + 2, &st);      break;
    case 'Q': ok = host_parse_mic(line + 2, &st);      break;
    case 'D': ok = host_parse_dev(line + 2, &st);      break;
    case 'T': ok = host_parse_time(line + 2);          break;
    case 'W': ok = host_parse_wake(line + 2);          break;
    case 'X': ok = host_parse_display(line + 2);       break;
    case 'G': ok = host_parse_game(line + 2);          break;
    case 'E': ok = host_parse_err(line + 2);           break;
    default:
      host_diag.unknown_kind++;
      host_diag.lines_bad++;
      return;
  }

  if (ok == 0u)
  {
    host_diag.lines_bad++;
    return;
  }

  host_diag.lines_ok++;
  host_diag.last_rx_tick = HAL_GetTick();

  if (ok == 2u)
  {
    return;   /* 失败回执：上面已经计数，不改状态 */
  }

  st.valid = 1u;
  st.last_kind = (uint8_t)line[1];
  st.seq = host_state.seq + 1u;
  (void)memcpy((void *)&host_state, (const void *)&st, sizeof(st));
}

uint32_t host_link_age_ms(void)
{
  if (host_state.valid == 0u)
  {
    return 0xFFFFFFFFu;
  }
  return HAL_GetTick() - host_diag.last_rx_tick;
}

void host_link_init(void)
{
  (void)memset((void *)&host_state, 0, sizeof(host_state));
  (void)memset((void *)&host_diag, 0, sizeof(host_diag));

  host_diag.magic  = HOST_LINK_MAGIC;
  host_state.vol   = HOST_VOL_UNKNOWN;
  host_state.valid = 0u;
  s_tx_len         = 0u;
  s_tx_pending     = 0u;
  s_game_mode      = 0u;
}
