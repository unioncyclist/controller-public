/**
  ******************************************************************************
  * @file    tm1680.h
  * @brief   TM1680 软驱层：24ROW x 16COM、2 线 I2C、共阴 6x2 位 14 段面板
  ******************************************************************************
  * 测试分支（STM32F103C8T6 + TM1680 52 脚 LQFP）
  *
  * 接线（2026-11-11 用户指定，相对 tm1680 分支整体后移一个脚）：
  *   SCL = PA4 / SDA = PA5（SDA 必须开漏 + 上拉，否则读不到 ACK）
  * 供电：USB 5V 经降压电路得到 3V3（降压电路正在测试），所以默认
  *       PWM 5/16（16 档里的 31.25%，最接近"最大亮度 1/3"）。
  * 从机地址字节：1110 01 A1 A0，即 0xE4 + 2*A1 + A0（A1/A0 内置上拉）
  * 显示配置：24ROW x 16COM + 16COM N-MOS 直驱（共阴）
  *
  * 本文件沿用 tm1680 分支的双模块级联测试驱动：
  *   - 支持同一 I2C 总线上多颗 TM1680（地址 0xE4..0xE7），每颗独立帧缓存
  *   - 保留级联模式命令：SLAVE MODE 0x90 / RC Master Mode0 0x98 / RC Master Mode1 0x9A
  *   - 默认亮度改为 PWM 5/16（≈1/3 满亮度）；运行期可用 tm1680_set_duty_at() 改亮度
  *   - 串口（USART3 PB10/PB11）+ USB CDC 双路可用，诊断以串口为主，ST-Link 读 RAM 仍保留
  *
  * 段映射（ROW 编号 -> 物理笔画，2026-10-29 由用户确认，与规格书三张接线图一致）：
  *   0  右下角竖 (C)        5  下半中间竖 (M)          10 中间横左半 (G1)
  *   1  小数点   (DP)       6  下半中间->左下撇 (N)     11 右上->中间斜 (K)
  *   2  最下面横 (D)        7  左下角竖 (E)            12 上方->中间竖 (J)
  *   3  中间横右半 (G2)     8  右上角竖 (B)            13 左上->中间斜 (H)
  *   4  下半中间->右下捺 (L) 9 最上面横 (A)            14 左上角竖 (F)
  ******************************************************************************
  */

#ifndef __TM1680_H__
#define __TM1680_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* ----------------------------- 接线（唯一改线处） ---------------------------- */
#define TM1680_SCL_GPIO_Port   GPIOA
#define TM1680_SCL_Pin         GPIO_PIN_4

#define TM1680_SDA_GPIO_Port   GPIOA
#define TM1680_SDA_Pin         GPIO_PIN_5

/* ------------------------------- 器件与安全参数 ----------------------------- */
#define TM1680_ADDR_DEFAULT          0xE4u  /* 1110 01 00（A1=A0=0） */
#define TM1680_COM_COUNT             12u    /* 实际接线用于 12 位 */
#define TM1680_ROW_COUNT             15u    /* 实际接线用于 15 条笔画 */
#define TM1680_SEG_PER_DIGIT_MAX     15u    /* 每位点亮上限；按用户指示放开，不再按 7 段限 */
#define TM1680_RAM_NIBBLES           96u    /* 24 ROW x 16 COM / 4 */
#define TM1680_RAM_BYTES             48u    /* 一次页写长度 */

#define TM1680_MAX_DEVICES           4u     /* 同一总线最多 4 颗（A1/A0 两位） */

/* -------------------------------- 命令码 ----------------------------------- */
#define TM1680_CMD_SYS_DIS           0x80u  /* 关闭系统时钟和 LED 循环（上电默认） */
#define TM1680_CMD_SYS_EN            0x81u  /* 开振荡器 */
#define TM1680_CMD_LED_OFF           0x82u
#define TM1680_CMD_LED_ON            0x83u
#define TM1680_CMD_BLINK_OFF         0x88u
#define TM1680_CMD_BLINK_2HZ         0x89u
#define TM1680_CMD_BLINK_1HZ         0x8Au
#define TM1680_CMD_BLINK_HALF_HZ     0x8Bu
#define TM1680_CMD_SLAVE             0x90u  /* 1001-0XXX：外置振荡，时钟/同步从 OSC/SYNC 输入 */
#define TM1680_CMD_RC_MASTER_MODE0   0x98u  /* 1001-100X：内置 RC，OSC 低/SYNC 高，仅单芯片 */
#define TM1680_CMD_RC_MASTER_MODE1   0x9Au  /* 1001-101X：内置 RC，OSC 输出时钟/SYNC 输出同步 */
#define TM1680_CMD_COM_16COM_NMOS    0xA4u  /* 16COM + N-MOS（共阴直驱） */
#define TM1680_CMD_COM_8COM_NMOS     0xA0u
#define TM1680_PWM_1_16              0xB0u  /* 亮度最低档 */
#define TM1680_PWM_2_16              0xB1u
#define TM1680_PWM_5_16              0xB4u  /* 5/16（31.25%）：最接近"最大亮度 1/3" */
#define TM1680_PWM_16_16             0xBFu  /* 亮度最高档 16/16 */

/* 默认亮度：5/16。16 档 PWM 里 1/3 × 16 = 5.33，只能取 5/16（31.25%）或
 * 6/16（37.5%），取更接近 1/3 的 5/16。3V3 来自 USB 5V 降压电路，
 * 提亮后的纹波/掉压尚未实测，长时间满载跑之前先确认供电。 */
#define TM1680_PWM_DEFAULT            TM1680_PWM_5_16

/* ------------------------------ ROW -> 笔画 --------------------------------- */
#define TM1680_ROW_C     0u    /* 右下角竖 */
#define TM1680_ROW_DP    1u    /* 小数点 */
#define TM1680_ROW_D     2u    /* 最下面横 */
#define TM1680_ROW_G2    3u    /* 中间横右半 */
#define TM1680_ROW_L     4u    /* 下半中间 -> 右下捺 */
#define TM1680_ROW_M     5u    /* 下半中间竖 */
#define TM1680_ROW_N     6u    /* 下半中间 -> 左下撇 */
#define TM1680_ROW_E     7u    /* 左下角竖 */
#define TM1680_ROW_B     8u    /* 右上角竖 */
#define TM1680_ROW_A     9u    /* 最上面横 */
#define TM1680_ROW_G1    10u   /* 中间横左半 */
#define TM1680_ROW_K     11u   /* 右上 -> 中间斜 */
#define TM1680_ROW_J     12u   /* 上方 -> 中间竖 */
#define TM1680_ROW_H     13u   /* 左上 -> 中间斜 */
#define TM1680_ROW_F     14u   /* 左上角竖 */

/* --------------------------------- 返回码 ---------------------------------- */
#define TM1680_OK                 0
#define TM1680_ERR_NO_DEVICE     (-1)   /* 总线无应答 / 未探测 */
#define TM1680_ERR_NACK          (-2)   /* 传输中途 NACK */
#define TM1680_ERR_SEG_LIMIT     (-3)   /* 超过每位点亮段数上限，已拒绝下发 */
#define TM1680_ERR_PARAM         (-4)
#define TM1680_ERR_INDEX         (-5)   /* 设备下标越界 */
#define TM1680_ERR_BUS           (-6)   /* SDA 被从机拉住（总线锁死），9 时钟解锁也失败 */

/* --------------------------- 诊断块（ST-Link 读 RAM） ------------------------ */
/* 正常情况看串口即可；ST-Link 读这块 RAM 作为兜底：
 *   arm-none-eabi-nm Debug/测试.elf | grep tm1680_diag   -> 地址
 *   STM32_Programmer_CLI.exe -c port=SWD mode=hotplug -r32 <addr> 0x50
 * magic = 0x30384D54（小端字节 'T','M','8','0'）
 * 注意：2026-10-30 起在末尾追加了 dev_count/dev_addr/dev_err，读长度请用 0x50。
 */
typedef struct
{
  uint32_t          magic;    /* TM1680_DIAG_MAGIC */
  volatile uint32_t stage;    /* 当前相位 0..6，0 = 尚未启动 */
  volatile int32_t  err;      /* 最近一次错误码，0 = 正常 */
  volatile uint32_t addr;     /* 探测到的第一颗从机地址字节 */
  volatile uint32_t step;     /* 相位内步骤号 */
  volatile uint32_t lit_max;  /* 观测到的“单一位最多点亮段数” */
  volatile char     msg[20];  /* 20 字节 ASCII 备注，如 "P4 labels" */
  /* --- 2026-10-30 双模块扩展（追加在末尾，旧字段偏移不变） --- */
  volatile uint32_t dev_count;      /* 探测到的设备数量 */
  volatile uint32_t dev_addr[4];    /* 各设备地址，未用为 0 */
  volatile int32_t  dev_err[4];     /* 各设备最近错误码 */
} tm1680_diag_t;

#define TM1680_DIAG_MAGIC  0x30384D54u

extern tm1680_diag_t tm1680_diag;

/* --------------------------------- 设备表 ---------------------------------- */
typedef struct
{
  uint8_t  addr;                     /* 从机地址字节 */
  uint8_t  fb[TM1680_RAM_NIBBLES];   /* 该设备的帧缓存 */
  uint32_t lit_max;                  /* 该设备观测到的单一位最多点亮段数 */
  int32_t  err;                      /* 该设备最近错误码 */
} tm1680_dev_t;

/* --------------------------------- API ------------------------------------ */
/* 复位总线 + 探测 0xE4..0xE7，记录所有 ACK 的设备；返回数量。只读，不写芯片。
 * 探测前会先做一次总线解锁：SDA 被从机拉住时返回 0 并置 TM1680_ERR_BUS，
 * 避免把"SDA 一直被拉低"误判成"所有地址都 ACK"。 */
uint8_t tm1680_probe_all(void);

/* 总线状态检查/解锁：
 *   tm1680_sda_idle()  1 = SDA 空闲高电平（正常），0 = 被拉低（锁死）
 *   tm1680_bus_recover() 补最多 9 个 SCL 时钟 + STOP，返回 1 = 解锁成功
 * 典型场景：MCU 单独复位、TM1680 还带着旧 RAM 在跑，或上电时序错位。 */
uint8_t tm1680_sda_idle(void);
uint8_t tm1680_bus_recover(void);

/* 已探测到的设备数量 / 第 idx 颗的地址（越界返回 0） */
uint8_t tm1680_count(void);
uint8_t tm1680_addr(uint8_t idx);

/* 按设备下发单条命令（开始 + 地址 + 命令 + 停止） */
int tm1680_cmd_at(uint8_t idx, uint8_t cmd);

/* 清空某设备帧缓存（不下发） */
int tm1680_clear_at(uint8_t idx);

/* 置/清像素：digit = COM 号 0..11，row = ROW 号 0..14 */
int tm1680_set_pixel_at(uint8_t idx, uint8_t digit, uint8_t row, uint8_t on);

/* 用 15 位掩码（bit r = ROW r）写入某设备的某一位 */
int tm1680_set_mask_at(uint8_t idx, uint8_t digit, uint16_t row_mask);

/* 用字形（见 tm1680.c 的字形表）写入某设备某一位；未知字符按空白处理 */
int tm1680_set_char_at(uint8_t idx, uint8_t digit, char ch);

/* 把某设备整帧（48 字节）一次页写下去 */
int tm1680_flush_at(uint8_t idx);

/* 设置亮度档：duty = 0..15 -> PWM 1/16..16/16（0 = 最暗）。写入后立即生效。 */
int tm1680_set_duty_at(uint8_t idx, uint8_t duty);

/* 单设备初始化：SYS DIS -> COM(0xA4) -> PWM(TM1680_PWM_DEFAULT) -> SYS EN -> 清屏 -> LED ON */
int tm1680_init_single_at(uint8_t idx);

/* ------------------------- 兼容旧单设备 demo 的薄封装 ------------------------ */
/* 旧 tm1680_test.c 继续使用这些名字，全部作用在 device 0 上。 */
uint8_t tm1680_probe(void);
int tm1680_init(void);
int tm1680_send_cmd(uint8_t cmd);
void tm1680_clear(void);
int tm1680_set_pixel(uint8_t digit, uint8_t row, uint8_t on);
int tm1680_set_mask(uint8_t digit, uint16_t row_mask);
int tm1680_set_char(uint8_t digit, char ch);
int tm1680_flush(void);
uint32_t tm1680_lit_max(void);
uint8_t tm1680_is_inited(void);

#ifdef __cplusplus
}
#endif

#endif /* __TM1680_H__ */
