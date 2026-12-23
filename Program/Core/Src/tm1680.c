/**
  ******************************************************************************
  * @file    tm1680.c
  * @brief   TM1680 软 I2C 驱动（多设备）+ 显示帧缓存
  ******************************************************************************
  * 仅在 USER CODE 范围内使用，不改 CubeMX 生成的初始化与 HAL：
  *   - SDA(PA5) 在 bus_init() 里重配为开漏输出（读 ACK 必需），不动 .ioc
  *   - SCL(PA4) 推挽输出；PA4/PA5 在 .ioc 里本来就是 GPIO_Output，可被本文件重配
  *   - 微秒延时用 DWT->CYCCNT，不依赖 SysTick/HAL_Delay
  *
  * 2026-11-11 起在"测试"分支上使用：
  *   - 接线改为 SCL=PA4 / SDA=PA5（相对 tm1680 分支整体后移一个脚）
  *   - 默认亮度 PWM 5/16（≈1/3 满亮度），因为 3V3 来自 USB 5V 降压电路
  *   - 仍保留多设备探测与级联命令，单颗/两颗模块都能用
  ******************************************************************************
  */

#include "tm1680.h"

#include <string.h>

/* --------------------------- 诊断块（非 static） ---------------------------- */
tm1680_diag_t tm1680_diag;

/* -------------------------------- 位操作宏 -------------------------------- */
#define SCL_H()   (TM1680_SCL_GPIO_Port->BSRR = TM1680_SCL_Pin)
#define SCL_L()   (TM1680_SCL_GPIO_Port->BRR  = TM1680_SCL_Pin)
#define SDA_H()   (TM1680_SDA_GPIO_Port->BSRR = TM1680_SDA_Pin)
#define SDA_L()   (TM1680_SDA_GPIO_Port->BRR  = TM1680_SDA_Pin)
#define SDA_IN()  ((TM1680_SDA_GPIO_Port->IDR & TM1680_SDA_Pin) != 0u)

/* 50 kHz：规格书 VDD 2.4~5.5V 下 fSCL <= 100 kHz，留一倍余量给弱上拉 */
#define TM1680_I2C_HALF_US   10u

/* 设备表：s_dev[idx].fb[row * 4 + com / 4] 的 bit(com % 4) = 该像素亮 */
static tm1680_dev_t s_dev[TM1680_MAX_DEVICES];
static uint8_t      s_dev_count;
static uint8_t      s_inited;   /* 兼容旧 demo：device 0 是否初始化成功 */

/* --------------------------------- 延时 ----------------------------------- */
static void dwt_enable(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0u;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static void delay_us(uint32_t us)
{
  uint32_t start = DWT->CYCCNT;
  uint32_t ticks = us * (SystemCoreClock / 1000000u);

  if (ticks == 0u)
  {
    ticks = 1u;
  }
  while ((uint32_t)(DWT->CYCCNT - start) < ticks)
  {
  }
}

/* ------------------------------- 总线初始化 -------------------------------- */
static void bus_init(void)
{
  GPIO_InitTypeDef init = {0};

  /* SCL：推挽输出，空闲高电平（TM1680 的 SCL 只作输入） */
  HAL_GPIO_WritePin(TM1680_SCL_GPIO_Port, TM1680_SCL_Pin, GPIO_PIN_SET);
  init.Pin   = TM1680_SCL_Pin;
  init.Mode  = GPIO_MODE_OUTPUT_PP;
  init.Pull  = GPIO_PULLUP;
  init.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(TM1680_SCL_GPIO_Port, &init);

  /* SDA：开漏 + 上拉。写 1 只是释放总线，读 IDR 得到真实电平 -> 可读 ACK */
  HAL_GPIO_WritePin(TM1680_SDA_GPIO_Port, TM1680_SDA_Pin, GPIO_PIN_SET);
  init.Pin   = TM1680_SDA_Pin;
  init.Mode  = GPIO_MODE_OUTPUT_OD;
  init.Pull  = GPIO_PULLUP;
  init.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(TM1680_SDA_GPIO_Port, &init);
}

/* ------------------------------ I2C 基本动作 -------------------------------- */
static void i2c_start(void)
{
  SDA_H();
  SCL_H();
  delay_us(TM1680_I2C_HALF_US);
  SDA_L();
  delay_us(TM1680_I2C_HALF_US);
  SCL_L();
  delay_us(TM1680_I2C_HALF_US);
}

static void i2c_stop(void)
{
  SDA_L();
  delay_us(TM1680_I2C_HALF_US);
  SCL_H();
  delay_us(TM1680_I2C_HALF_US);
  SDA_H();
  delay_us(TM1680_I2C_HALF_US);
}

/* 返回 1 = 收到 ACK，0 = NACK */
static uint8_t i2c_write_byte(uint8_t byte)
{
  uint8_t i;
  uint8_t ack;

  for (i = 0u; i < 8u; i++)
  {
    if ((byte & 0x80u) != 0u)
    {
      SDA_H();
    }
    else
    {
      SDA_L();
    }
    delay_us(TM1680_I2C_HALF_US);
    SCL_H();
    delay_us(TM1680_I2C_HALF_US);
    SCL_L();
    byte = (uint8_t)(byte << 1);
  }

  /* 第 9 个时钟：释放 SDA，让从机拉低表示 ACK */
  SDA_H();
  delay_us(TM1680_I2C_HALF_US);
  SCL_H();
  delay_us(TM1680_I2C_HALF_US);
  ack = SDA_IN() ? 0u : 1u;
  SCL_L();
  delay_us(TM1680_I2C_HALF_US);
  return ack;
}

/* ------------------------------- 设备表工具 -------------------------------- */
static tm1680_dev_t *dev_ptr(uint8_t idx)
{
  if (idx >= s_dev_count)
  {
    return 0;
  }
  return &s_dev[idx];
}

static void dev_set_err(uint8_t idx, int32_t err)
{
  if (idx < TM1680_MAX_DEVICES)
  {
    s_dev[idx].err = err;
    tm1680_diag.dev_err[idx] = err;
  }
}

/* 只发“地址字节”探测，不写任何寄存器；返回 1 = ACK */
static uint8_t i2c_probe_addr(uint8_t addr)
{
  uint8_t ack;

  i2c_start();
  ack = i2c_write_byte(addr);
  i2c_stop();
  return ack;
}

/* ------------------------------ 总线解锁 ----------------------------------- */
/* 从机（TM1680）在等 SCL 时钟时会把 SDA 一直拉低；此时主机发任何地址都会读到
 * "SDA 低 = ACK"，于是所有地址都像在线，写入全是假的。标准解锁办法：
 * 主机补最多 9 个 SCL 时钟，让从机把当前字节发完并释放 SDA，再补一个 STOP。
 * 返回 1 = 解锁成功（SDA 已回到高电平）。 */
static void i2c_stop_force(void)
{
  SCL_L();
  delay_us(TM1680_I2C_HALF_US);
  SDA_L();
  delay_us(TM1680_I2C_HALF_US);
  SCL_H();
  delay_us(TM1680_I2C_HALF_US);
  SDA_H();
  delay_us(TM1680_I2C_HALF_US);
}

uint8_t tm1680_bus_recover(void)
{
  uint8_t i;

  bus_init();
  dwt_enable();

  SDA_H();
  delay_us(TM1680_I2C_HALF_US);
  if (SDA_IN() != 0u)
  {
    i2c_stop_force();          /* 本来就空闲：补 STOP，让从机状态机回到空闲 */
    return 1u;
  }

  for (i = 0u; i < 9u; i++)
  {
    SCL_L();
    delay_us(TM1680_I2C_HALF_US);
    SCL_H();
    delay_us(TM1680_I2C_HALF_US);
    if (SDA_IN() != 0u)        /* 从机已释放 SDA，可以收尾 */
    {
      break;
    }
  }
  i2c_stop_force();
  return (SDA_IN() != 0u) ? 1u : 0u;
}

uint8_t tm1680_sda_idle(void)
{
  dwt_enable();                /* 保证下面的微秒延时不会因为 DWT 没开而空转 */
  SDA_H();
  delay_us(TM1680_I2C_HALF_US);
  return (SDA_IN() != 0u) ? 1u : 0u;
}

/* -------------------------------- 探测设备 --------------------------------- */
/* 按 0xE4/0xE5/0xE6/0xE7 顺序探测，记录所有 ACK 的设备（同一总线最多 4 颗）。*/
uint8_t tm1680_probe_all(void)
{
  static const uint8_t candidates[TM1680_MAX_DEVICES] =
  {
    TM1680_ADDR_DEFAULT, 0xE5u, 0xE6u, 0xE7u
  };
  uint8_t i;

  bus_init();
  dwt_enable();
  s_dev_count = 0u;
  (void)memset(s_dev, 0, sizeof(s_dev));
  tm1680_diag.magic     = TM1680_DIAG_MAGIC;   /* 诊断块有效标记（'T','M','8','0'） */
  tm1680_diag.addr      = 0u;
  tm1680_diag.dev_count = 0u;

  /* 先解锁总线：SDA 被拉住时探测出来的"在线设备"是假的（通常是 4 颗） */
  if (tm1680_bus_recover() == 0u)
  {
    tm1680_diag.err = TM1680_ERR_BUS;
    return 0u;
  }
  tm1680_diag.err = TM1680_OK;

  for (i = 0u; i < TM1680_MAX_DEVICES; i++)
  {
    if (i2c_probe_addr(candidates[i]) != 0u)
    {
      s_dev[s_dev_count].addr = candidates[i];
      s_dev[s_dev_count].err  = TM1680_OK;
      s_dev_count++;
    }
  }

  tm1680_diag.addr      = (s_dev_count > 0u) ? s_dev[0].addr : 0u;
  tm1680_diag.dev_count = s_dev_count;
  for (i = 0u; i < TM1680_MAX_DEVICES; i++)
  {
    tm1680_diag.dev_addr[i] = (i < s_dev_count) ? s_dev[i].addr : 0u;
    tm1680_diag.dev_err[i]  = (i < s_dev_count) ? s_dev[i].err : 0;
  }
  return s_dev_count;
}

uint8_t tm1680_count(void)
{
  return s_dev_count;
}

uint8_t tm1680_addr(uint8_t idx)
{
  const tm1680_dev_t *d = dev_ptr(idx);

  return (d != 0) ? d->addr : 0u;
}

/* 兼容旧 demo：探测全部，返回第一颗地址 */
uint8_t tm1680_probe(void)
{
  (void)tm1680_probe_all();
  return (s_dev_count > 0u) ? s_dev[0].addr : 0u;
}

/* --------------------------------- 命令 ----------------------------------- */
int tm1680_cmd_at(uint8_t idx, uint8_t cmd)
{
  tm1680_dev_t *d = dev_ptr(idx);
  int ret = TM1680_OK;

  if (d == 0)
  {
    return TM1680_ERR_INDEX;
  }

  i2c_start();
  if (i2c_write_byte(d->addr) == 0u)
  {
    i2c_stop();
    ret = TM1680_ERR_NACK;
  }
  else if (i2c_write_byte(cmd) == 0u)
  {
    i2c_stop();
    ret = TM1680_ERR_NACK;
  }
  else
  {
    i2c_stop();
  }

  if (ret != TM1680_OK)
  {
    dev_set_err(idx, ret);
  }
  return ret;
}

/* ------------------------------ 帧缓存操作 ---------------------------------- */
int tm1680_clear_at(uint8_t idx)
{
  tm1680_dev_t *d = dev_ptr(idx);

  if (d == 0)
  {
    return TM1680_ERR_INDEX;
  }
  (void)memset(d->fb, 0, sizeof(d->fb));
  return TM1680_OK;
}

int tm1680_set_pixel_at(uint8_t idx, uint8_t digit, uint8_t row, uint8_t on)
{
  tm1680_dev_t *d = dev_ptr(idx);
  uint8_t fb_idx;
  uint8_t bit;

  if (d == 0)
  {
    return TM1680_ERR_INDEX;
  }
  if ((digit >= 16u) || (row >= 24u))
  {
    return TM1680_ERR_PARAM;
  }
  fb_idx = (uint8_t)((row * 4u) + (digit / 4u));
  bit    = (uint8_t)(1u << (digit % 4u));
  if (on != 0u)
  {
    d->fb[fb_idx] |= bit;
  }
  else
  {
    d->fb[fb_idx] &= (uint8_t)~bit;
  }
  return TM1680_OK;
}

int tm1680_set_mask_at(uint8_t idx, uint8_t digit, uint16_t row_mask)
{
  uint8_t row;

  if (dev_ptr(idx) == 0)
  {
    return TM1680_ERR_INDEX;
  }
  if (digit >= 16u)
  {
    return TM1680_ERR_PARAM;
  }
  for (row = 0u; row < TM1680_ROW_COUNT; row++)
  {
    (void)tm1680_set_pixel_at(idx, digit, row, (uint8_t)((row_mask >> row) & 1u));
  }
  return TM1680_OK;
}

/* ------------------------------- 字形表 ----------------------------------- */
/* 只用 ROW 号组成的位掩码；本轮放开了段数限制，补上 8 段“8”。 */
#define SEG(r)   ((uint16_t)(1u << (r)))

typedef struct
{
  char     ch;
  uint16_t mask;
} tm1680_glyph_t;

static const tm1680_glyph_t s_font[] =
{
  { '0', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) |
         SEG(TM1680_ROW_D) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_F) },            /* 6 */

  { '1', SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) },                                 /* 2 */
  { '2', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_G1) |
         SEG(TM1680_ROW_G2) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_D) },            /* 6 */
  { '3', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_G1) |
         SEG(TM1680_ROW_G2) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_D) },            /* 6 */
  { '4', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_G1) | SEG(TM1680_ROW_G2) |
         SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) },                                 /* 5 */
  { '5', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_G1) |
         SEG(TM1680_ROW_G2) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_D) },            /* 6 */
  { '6', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_D) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_G2) |
         SEG(TM1680_ROW_G1) },                                                    /* 7 */
  { '7', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) },             /* 3 */
  { '8', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) |
         SEG(TM1680_ROW_D) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_F) |
         SEG(TM1680_ROW_G1) | SEG(TM1680_ROW_G2) },                               /* 8 */
  { '9', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_G1) |
         SEG(TM1680_ROW_G2) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_D) |
         SEG(TM1680_ROW_F) },                                                     /* 7 */

  { 'A', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) |
         SEG(TM1680_ROW_E) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_G1) |
         SEG(TM1680_ROW_G2) },                                                    /* 7 */
  { 'b', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_D) |
         SEG(TM1680_ROW_C) | SEG(TM1680_ROW_G2) | SEG(TM1680_ROW_G1) },           /* 6 */
  { 'C', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_D) },                                                     /* 4 */
  { 'd', SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_D) |
         SEG(TM1680_ROW_E) | SEG(TM1680_ROW_G2) | SEG(TM1680_ROW_G1) },           /* 6 */
  { 'E', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_D) | SEG(TM1680_ROW_G1) | SEG(TM1680_ROW_G2) },           /* 6 */
  { 'F', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_G1) },                                                    /* 4 */
  { 'H', SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_F) | SEG(TM1680_ROW_G1) | SEG(TM1680_ROW_G2) },           /* 6 */
  { 'L', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_D) },             /* 3 */
  { 'O', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) |
         SEG(TM1680_ROW_D) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_F) },             /* 6 */
  { 'P', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_F) |
         SEG(TM1680_ROW_E) | SEG(TM1680_ROW_G1) | SEG(TM1680_ROW_G2) },           /* 6 */
  { 't', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_D) |
         SEG(TM1680_ROW_G1) | SEG(TM1680_ROW_G2) },                               /* 5 */
  { 'u', SEG(TM1680_ROW_C) | SEG(TM1680_ROW_D) | SEG(TM1680_ROW_E) },             /* 3 */
  { 'r', SEG(TM1680_ROW_E) | SEG(TM1680_ROW_G2) },                                /* 2 */

  /* --- 2026-11-18/19：显示数据类型标签用的大写字母（CPU/GPU/ULT%/POW/VRAM/RAM） ---
   * 14 段米字管按几何形状拼，尽量做成全大写（M/W 用整高竖笔 + 上/下斜笔）；
   * 未知字符仍按空白处理，不影响原有数字/单位。 */
  { 'D', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) |
         SEG(TM1680_ROW_D) | SEG(TM1680_ROW_J) | SEG(TM1680_ROW_M) },             /* 2026-11-25 用户要求：HEAD 的 D 用米字大写 D —— 顶/底横 + 右竖 + 中间整竖（左侧不封口，区别于 0/O） */
  { 'G', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_D) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_G2) },            /* 6：C + 中间右半横 */
  { 'M', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_B) |
         SEG(TM1680_ROW_C) | SEG(TM1680_ROW_H) | SEG(TM1680_ROW_K) },             /* 6：整高左右竖 + 上方倒 V */
  { 'R', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_B) | SEG(TM1680_ROW_G1) | SEG(TM1680_ROW_G2) |
         SEG(TM1680_ROW_L) },                                                    /* 7：P + 右下斜腿 */
  { 'T', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_J) | SEG(TM1680_ROW_M) },             /* 3：上横 + 中间整竖 */
  { 'U', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_D) |
         SEG(TM1680_ROW_C) | SEG(TM1680_ROW_B) },                                /* 5：左右竖 + 下横 */
  { 'V', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_K) | SEG(TM1680_ROW_N) },                                 /* 4：整高左竖 + 右上→左下长斜（贴近实机 V 款式，略向左倾） */
  { 'W', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_B) |
         SEG(TM1680_ROW_C) | SEG(TM1680_ROW_N) | SEG(TM1680_ROW_L) },             /* 6：整高左右竖 + 下方正 V */

  /* --- 2026-11-19：补齐大写字母，让 PC 发来的任意四位设备短名都能显示
   * （SPKR/HEAD/BUDS/HDMI…）以及回显超时的 "XXXX"。至此 A-Z 全齐；
   * 小写仍走 glyph_lookup() 的二次大写查表。 */
  { 'B', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_D) |
         SEG(TM1680_ROW_C) | SEG(TM1680_ROW_G2) | SEG(TM1680_ROW_G1) },           /* 6：同小写 b */
  { 'I', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_J) | SEG(TM1680_ROW_M) |
         SEG(TM1680_ROW_D) },                                                    /* 4：上下横 + 中间整竖 */
  { 'J', SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_D) },             /* 3：右侧竖 + 下横 */
  { 'K', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) |
         SEG(TM1680_ROW_K) | SEG(TM1680_ROW_L) },                                 /* 4：左竖 + 右上下两斜 */
  { 'N', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_B) |
         SEG(TM1680_ROW_C) | SEG(TM1680_ROW_H) | SEG(TM1680_ROW_L) },             /* 6：左右竖 + 左上→右下长斜 */
  { 'Q', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_B) | SEG(TM1680_ROW_C) |
         SEG(TM1680_ROW_D) | SEG(TM1680_ROW_E) | SEG(TM1680_ROW_F) |
         SEG(TM1680_ROW_L) },                                                    /* 7：O + 右下短尾 */
  { 'S', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_F) | SEG(TM1680_ROW_G1) |
         SEG(TM1680_ROW_G2) | SEG(TM1680_ROW_C) | SEG(TM1680_ROW_D) },            /* 6：同数字 5 */
  { 'X', SEG(TM1680_ROW_H) | SEG(TM1680_ROW_K) |
         SEG(TM1680_ROW_L) | SEG(TM1680_ROW_N) },                                 /* 4：两条对角交叉 */
  { 'Y', SEG(TM1680_ROW_H) | SEG(TM1680_ROW_K) | SEG(TM1680_ROW_M) },             /* 3：上两斜 + 下半中间竖 */
  { 'Z', SEG(TM1680_ROW_A) | SEG(TM1680_ROW_D) |
         SEG(TM1680_ROW_K) | SEG(TM1680_ROW_N) },                                 /* 4：上下横 + 右上→左下长斜 */

  { '%', SEG(TM1680_ROW_F) | SEG(TM1680_ROW_C) |
         SEG(TM1680_ROW_K) | SEG(TM1680_ROW_N) },                                 /* 4：左上竖+右下竖+右上/左下斜（近似百分号） */
  { '-', SEG(TM1680_ROW_G1) | SEG(TM1680_ROW_G2) },                               /* 2 */
  { ' ', 0u },
};

static uint16_t glyph_lookup(char ch)
{
  uint32_t i;

  for (i = 0u; i < (sizeof(s_font) / sizeof(s_font[0])); i++)
  {
    if (s_font[i].ch == ch)
    {
      return s_font[i].mask;
    }
  }
  /* 先按原字符查（'b'/'d' 有独立表项），查不到再按大写重试 */
  if ((ch >= 'a') && (ch <= 'z'))
  {
    ch = (char)(ch - 'a' + 'A');
    for (i = 0u; i < (sizeof(s_font) / sizeof(s_font[0])); i++)
    {
      if (s_font[i].ch == ch)
      {
        return s_font[i].mask;
      }
    }
  }
  return 0u;
}

int tm1680_set_char_at(uint8_t idx, uint8_t digit, char ch)
{
  return tm1680_set_mask_at(idx, digit, glyph_lookup(ch));
}

/* ------------------------------- 段数统计 ---------------------------------- */
static uint32_t max_lit_per_digit(const uint8_t *fb)
{
  uint32_t com;
  uint32_t row;
  uint32_t best = 0u;

  for (com = 0u; com < 16u; com++)
  {
    uint32_t lit = 0u;

    for (row = 0u; row < 24u; row++)
    {
      uint8_t nib = fb[(row * 4u) + (com / 4u)];
      if ((nib & (uint8_t)(1u << (com % 4u))) != 0u)
      {
        lit++;
      }
    }
    if (lit > best)
    {
      best = lit;
    }
  }
  return best;
}

uint32_t tm1680_lit_max(void)
{
  return tm1680_diag.lit_max;
}

/* --------------------------------- 下发 ------------------------------------ */
int tm1680_flush_at(uint8_t idx)
{
  tm1680_dev_t *d = dev_ptr(idx);
  uint8_t data[TM1680_RAM_BYTES];
  uint32_t i;
  uint32_t lit;

  if (d == 0)
  {
    return TM1680_ERR_INDEX;
  }

  lit = max_lit_per_digit(d->fb);
  if (lit > d->lit_max)
  {
    d->lit_max = lit;
  }
  if (lit > tm1680_diag.lit_max)
  {
    tm1680_diag.lit_max = lit;
  }
  /* 上限 15 段；当前面板最多 15 条笔画，正常情况下不会触发 */
  if (lit > TM1680_SEG_PER_DIGIT_MAX)
  {
    dev_set_err(idx, TM1680_ERR_SEG_LIMIT);
    return TM1680_ERR_SEG_LIMIT;
  }

  /* 1 个数据字节 = 地址 A（高 4 位）+ A+1（低 4 位） */
  for (i = 0u; i < TM1680_RAM_BYTES; i++)
  {
    data[i] = (uint8_t)(((d->fb[2u * i] & 0x0Fu) << 4) | (d->fb[2u * i + 1u] & 0x0Fu));
  }

  i2c_start();
  if (i2c_write_byte(d->addr) == 0u)
  {
    i2c_stop();
    dev_set_err(idx, TM1680_ERR_NACK);
    return TM1680_ERR_NACK;
  }
  if (i2c_write_byte(0x00u) == 0u)          /* 显示 RAM 起始地址 0x00 */
  {
    i2c_stop();
    dev_set_err(idx, TM1680_ERR_NACK);
    return TM1680_ERR_NACK;
  }
  for (i = 0u; i < TM1680_RAM_BYTES; i++)
  {
    if (i2c_write_byte(data[i]) == 0u)
    {
      i2c_stop();
      dev_set_err(idx, TM1680_ERR_NACK);
      return TM1680_ERR_NACK;
    }
  }
  i2c_stop();
  return TM1680_OK;
}

/* -------------------------------- 亮度档 ---------------------------------- */
int tm1680_set_duty_at(uint8_t idx, uint8_t duty)
{
  if (dev_ptr(idx) == 0)
  {
    return TM1680_ERR_INDEX;
  }
  if (duty > 15u)
  {
    return TM1680_ERR_PARAM;
  }
  return tm1680_cmd_at(idx, (uint8_t)(TM1680_PWM_1_16 + duty));
}

/* -------------------------------- 单设备初始化 ------------------------------ */
/* 按规格书流程：SYS DIS -> COM -> PWM -> SYS EN -> 清 RAM -> LED ON */
int tm1680_init_single_at(uint8_t idx)
{
  int ret;

  if (dev_ptr(idx) == 0)
  {
    return TM1680_ERR_INDEX;
  }

  (void)tm1680_clear_at(idx);
  s_dev[idx].lit_max = 0u;

  ret = tm1680_cmd_at(idx, TM1680_CMD_SYS_DIS);
  if (ret == TM1680_OK)
  {
    ret = tm1680_cmd_at(idx, TM1680_CMD_COM_16COM_NMOS);
  }
  if (ret == TM1680_OK)
  {
    ret = tm1680_cmd_at(idx, TM1680_PWM_DEFAULT);
  }
  if (ret == TM1680_OK)
  {
    ret = tm1680_cmd_at(idx, TM1680_CMD_SYS_EN);
  }
  if (ret == TM1680_OK)
  {
    ret = tm1680_flush_at(idx);              /* 全 0，清空显存 */
  }
  if (ret == TM1680_OK)
  {
    ret = tm1680_cmd_at(idx, TM1680_CMD_LED_ON);
  }

  if (ret == TM1680_OK)
  {
    s_inited = 1u;
    tm1680_diag.err = TM1680_OK;
  }
  else
  {
    dev_set_err(idx, ret);
    tm1680_diag.err = ret;
  }
  return ret;
}

/* ------------------------- 兼容旧单设备 demo 的薄封装 ------------------------ */
int tm1680_init(void)
{
  return tm1680_init_single_at(0u);
}

int tm1680_send_cmd(uint8_t cmd)
{
  return tm1680_cmd_at(0u, cmd);
}

void tm1680_clear(void)
{
  (void)tm1680_clear_at(0u);
}

int tm1680_set_pixel(uint8_t digit, uint8_t row, uint8_t on)
{
  return tm1680_set_pixel_at(0u, digit, row, on);
}

int tm1680_set_mask(uint8_t digit, uint16_t row_mask)
{
  return tm1680_set_mask_at(0u, digit, row_mask);
}

int tm1680_set_char(uint8_t digit, char ch)
{
  return tm1680_set_char_at(0u, digit, ch);
}

int tm1680_flush(void)
{
  return tm1680_flush_at(0u);
}

uint8_t tm1680_is_inited(void)
{
  return s_inited;
}
