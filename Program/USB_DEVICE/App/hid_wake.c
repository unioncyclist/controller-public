#include "hid_wake.h"
#include "usbd_core.h"
#include "usbd_ctlreq.h"
#include "usbd_ioreq.h"

#if defined(STM32_HID_WAKE_PANEL_BUTTON) || !defined(STM32_HID_WAKE_STANDALONE)
/* Keep two follow-ups outside the initial display/HDMI resume transition. */
static const uint16_t movement_gaps[] = {0U, 100U, 100U, 1000U, 1800U};
#define WAKE_WINDOW_MS 5000U
#else
static const uint16_t movement_gaps[] = {0U};
#define WAKE_WINDOW_MS 2000U
#endif
#define WAKE_REPORT_COUNT (sizeof(movement_gaps) / sizeof(movement_gaps[0]))
#define INPUT_DEBOUNCE_MS 10U
#define RESUME_WAIT_MS    6U   /* >= 5 ms idle even with tick quantization */
#define RESUME_PULSE_MS   10U  /* USB device-driven K: 1..15 ms */

/* A boot mouse in both protocols: three button bits + padding, signed X/Y.
 * Always send buttons=0. No keyboard, LED, wheel, or HID output reports. */
/* F103 HAL copies PMA halfwords even for odd transfer lengths. Keep a spare
 * byte on every EP0 source (the host may request an odd descriptor prefix). */
static uint8_t report_desc[] = {
  0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, /* Generic Desktop / Mouse */
  0x09, 0x01, 0xA1, 0x00,             /* Pointer, physical collection */
  0x05, 0x09, 0x19, 0x01, 0x29, 0x03,
  0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, 0x81, 0x02,
  0x75, 0x05, 0x95, 0x01, 0x81, 0x03,
  0x05, 0x01, 0x09, 0x30, 0x09, 0x31,
  0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06,
  0xC0, 0xC0, 0, /* PMA padding, not part of the descriptor */
};
enum { REPORT_SIZE = HID_WAKE_REPORT_SIZE, REPORT_DESC_SIZE = HID_WAKE_REPORT_DESC_SIZE };
_Static_assert(sizeof(report_desc) == REPORT_DESC_SIZE + 1U, "report descriptor length");
#define HID_DESCRIPTOR_BYTES 9, 0x21, 0x11, 0x01, 0, 1, 0x22, LOBYTE(REPORT_DESC_SIZE), HIBYTE(REPORT_DESC_SIZE)
static uint8_t hid_desc[] = {HID_DESCRIPTOR_BYTES, 0}; /* PMA padding */
#ifdef STM32_HID_WAKE_STANDALONE
enum { CFG_SIZE = 34U };
static uint8_t cfg_desc[] = {
  9, 0x02, CFG_SIZE, 0, 1, 1, 0, 0xA0, 50, /* Bus-powered, remote wake, 100 mA */
  9, 0x04, 0, 0, 1, 3, 1, 2, 0,     /* HID / boot / mouse */
  HID_DESCRIPTOR_BYTES,
  7, 0x05, HID_WAKE_EP_IN, 3, REPORT_SIZE, 0, 10,
};
_Static_assert(sizeof(cfg_desc) == 34U, "configuration descriptor length");

/* pid.codes in-house test VID/PID; not globally unique and not for distribution. */
static uint8_t device_desc[] = {
  18, 0x01, 0, 2, 0, 0, 0, 64, 0x09, 0x12, 0x01, 0x00,
  0, 1, 0, USBD_IDX_PRODUCT_STR, 0, 1,
};
static uint8_t lang_desc[] = {4, 0x03, 0x09, 0x04};
static uint8_t str_buf[48];
#endif
static uint8_t wake_report[REPORT_SIZE + 1U] = {0, 1, 0};
static uint8_t neutral_report[REPORT_SIZE + 1U];
static uint8_t control_reply[2];
static uint8_t protocol, idle_rate, tx_busy;
static uint8_t pending, wake_in_flight, resume_sent;
static volatile uint8_t resume_active;
static uint8_t ready;
/* 1 = 允许产生鼠标移动/远程唤醒（默认）。游戏模式（`!G,1`）把它置 0：
 * 不排队新的移动请求、不驱动总线 resume；USB 描述符/端点不变，只是不再发报告。 */
static volatile uint8_t enabled = 1U;
#ifdef STM32_HID_WAKE_STANDALONE
static uint8_t raw_low, stable_low, armed;
static uint32_t raw_since;
#endif
static uint32_t request_at, suspended_at, last_report;
static volatile uint32_t resume_at;
static uint32_t last_movement;

/* Read-only SWD diagnostics. Retained across USB reset, cleared at MCU boot. */
volatile struct {
  uint32_t presses;
  uint32_t movement_completed;
} hid_wake_diag;

#ifdef STM32_HID_WAKE_STANDALONE
static uint8_t *device_descriptor(USBD_SpeedTypeDef speed, uint16_t *length)
{
  (void)speed;
  *length = sizeof(device_desc);
  return device_desc;
}

static uint8_t *language_descriptor(USBD_SpeedTypeDef speed, uint16_t *length)
{
  (void)speed;
  *length = sizeof(lang_desc);
  return lang_desc;
}

static uint8_t *product_descriptor(USBD_SpeedTypeDef speed, uint16_t *length)
{
  (void)speed;
  USBD_GetString((uint8_t *)"STM32 Wake Mouse", str_buf, length);
  return str_buf;
}

USBD_DescriptorsTypeDef HidWakeDescriptors = {
  .GetDeviceDescriptor = device_descriptor,
  .GetLangIDStrDescriptor = language_descriptor,
  .GetProductStrDescriptor = product_descriptor,
};

static uint8_t *configuration_descriptor(uint16_t *length)
{
  *length = sizeof(cfg_desc);
  return cfg_desc;
}
#endif

static uint8_t init(USBD_HandleTypeDef *dev, uint8_t cfg)
{
  (void)cfg;
  if (USBD_LL_OpenEP(dev, HID_WAKE_EP_IN, USBD_EP_TYPE_INTR, REPORT_SIZE) != USBD_OK)
  {
    return USBD_FAIL;
  }
  dev->ep_in[HID_WAKE_EP_IN & 0x0FU].is_used = 1U;
#ifdef STM32_HID_WAKE_STANDALONE
  dev->pClassData = &tx_busy; /* Reset/deinit sentinel; CDC owns it in composite mode. */
#endif
  ready = 1U;
  protocol = 1U;
  idle_rate = tx_busy = pending = wake_in_flight = resume_active = resume_sent = 0U;
  last_report = HAL_GetTick();
  return USBD_OK;
}

static uint8_t deinit(USBD_HandleTypeDef *dev, uint8_t cfg)
{
  (void)cfg;
  if (resume_active)
  {
    HAL_PCD_DeActivateRemoteWakeup(dev->pData);
  }
  USBD_LL_CloseEP(dev, HID_WAKE_EP_IN);
  dev->ep_in[HID_WAKE_EP_IN & 0x0FU].is_used = 0U;
#ifdef STM32_HID_WAKE_STANDALONE
  dev->pClassData = NULL;
#endif
  ready = 0U;
  dev->dev_remote_wakeup = 0U;
  tx_busy = pending = wake_in_flight = resume_active = resume_sent = 0U;
  return USBD_OK;
}

static uint8_t setup(USBD_HandleTypeDef *dev, USBD_SetupReqTypedef *req)
{
  /* Endpoint and device requests are handled by the ST core. */
  if (req->wIndex != HID_WAKE_INTERFACE)
  {
    goto stall;
  }
  if (req->bmRequest == 0x81U && req->bRequest == USB_REQ_GET_DESCRIPTOR &&
      LOBYTE(req->wValue) == 0U)
  {
    if (HIBYTE(req->wValue) == 0x22U)
    {
      return USBD_CtlSendData(dev, report_desc, MIN(req->wLength, REPORT_DESC_SIZE));
    }
    if (HIBYTE(req->wValue) == 0x21U)
    {
      return USBD_CtlSendData(dev, hid_desc, MIN(req->wLength, 9U));
    }
  }
  if (dev->dev_state != USBD_STATE_CONFIGURED)
  {
    goto stall;
  }
  if (req->bmRequest == 0xA1U)
  {
    if (req->bRequest == 0x01U && req->wValue == 0x0100U && req->wLength != 0U)
    {
      return USBD_CtlSendData(dev, neutral_report, MIN(req->wLength, REPORT_SIZE));
    }
    if (req->wValue == 0U && req->wLength == 1U)
    {
      if (req->bRequest == 0x02U || req->bRequest == 0x03U)
      {
        control_reply[0] = (req->bRequest == 0x02U) ? idle_rate : protocol;
        return USBD_CtlSendData(dev, control_reply, 1U);
      }
    }
  }
  if (req->bmRequest == 0x21U && req->wLength == 0U)
  {
    if (req->bRequest == 0x0AU && LOBYTE(req->wValue) == 0U)
    {
      idle_rate = HIBYTE(req->wValue);
      return USBD_OK;
    }
    if (req->bRequest == 0x0BU && req->wValue <= 1U)
    {
      protocol = (uint8_t)req->wValue;
      return USBD_OK;
    }
  }
  if (req->wValue == 0U)
  {
    if (req->bmRequest == 0x81U)
    {
      if (req->bRequest == USB_REQ_GET_INTERFACE && req->wLength == 1U)
        return USBD_CtlSendData(dev, &neutral_report[0], 1U);
      if (req->bRequest == USB_REQ_GET_STATUS && req->wLength == 2U)
        return USBD_CtlSendData(dev, neutral_report, 2U);
    }
    if (req->bmRequest == 0x01U && req->bRequest == USB_REQ_SET_INTERFACE && req->wLength == 0U)
      return USBD_OK;
  }

stall:
  USBD_CtlError(dev, req);
  return USBD_FAIL;
}

static uint8_t data_in(USBD_HandleTypeDef *dev, uint8_t epnum)
{
  (void)dev;
  if (epnum == (HID_WAKE_EP_IN & 0x0FU))
  {
    if (wake_in_flight) hid_wake_diag.movement_completed++;
    tx_busy = 0U;
    wake_in_flight = 0U;
  }
  return USBD_OK;
}

USBD_ClassTypeDef HidWakeClass = {
  .Init = init,
  .DeInit = deinit,
  .Setup = setup,
  .DataIn = data_in,
#ifdef STM32_HID_WAKE_STANDALONE
  .GetFSConfigDescriptor = configuration_descriptor,
#endif
};

void hid_wake_on_suspend(USBD_HandleTypeDef *dev)
{
  if (dev->dev_state != USBD_STATE_SUSPENDED)
  {
    suspended_at = HAL_GetTick();
    resume_sent = 0U;
    USBD_LL_Suspend(dev);
  }
}

static void queue_movement(uint32_t now)
{
  hid_wake_diag.presses++;
  if (ready && enabled)
  {
    request_at = now;
    pending = WAKE_REPORT_COUNT;
  }
}

#ifndef STM32_HID_WAKE_STANDALONE
/* 游戏模式开关（2026-12-05）：0 = 抑制 HID 鼠标唤醒。
 * 立刻撤销还没发出的移动请求；已经在总线上的包无法撤回（见文档 §0）。 */
void hid_wake_set_enabled(uint8_t en)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  enabled = (en != 0U) ? 1U : 0U;
  if (!enabled)
  {
    pending = 0U;
  }
  __set_PRIMASK(primask);
}

void hid_wake_start(USBD_HandleTypeDef *dev)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  if (dev->dev_state == USBD_STATE_CONFIGURED || dev->dev_state == USBD_STATE_SUSPENDED)
    queue_movement(HAL_GetTick());
  __set_PRIMASK(primask);
}

void hid_wake_cancel(void)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  pending = 0U;
  __set_PRIMASK(primask);
}
#else
static uint8_t sample_trigger(uint8_t low, uint32_t now)
{
  if (low != raw_low)
  {
    raw_low = low;
    raw_since = now;
  }
  if ((uint32_t)(now - raw_since) < INPUT_DEBOUNCE_MS) return 0U;
  if (!low)
  {
    stable_low = 0U;
    armed = 1U; /* Must observe released input before the first press. */
  }
  else if (!stable_low)
  {
    stable_low = 1U;
    return armed;
  }
  return 0U;
}

#endif

void hid_wake_tick(USBD_HandleTypeDef *dev)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  if (resume_active && (uint32_t)(HAL_GetTick() - resume_at) >= RESUME_PULSE_MS)
  {
    HAL_PCD_DeActivateRemoteWakeup(dev->pData);
    resume_active = 0U;
  }
  __set_PRIMASK(primask);
}

void hid_wake_poll(USBD_HandleTypeDef *dev, uint8_t trigger_low)
{
#ifdef STM32_HID_WAKE_STANDALONE
  uint8_t edge = sample_trigger(trigger_low, HAL_GetTick());
#else
  (void)trigger_low;
#endif
  uint32_t primask = __get_PRIMASK();
  __disable_irq(); /* Serialize with USB callbacks; never wait/delay with IRQs off. */

  uint32_t now = HAL_GetTick(); /* Suspend IRQ may have recorded a newer tick before the lock. */
#ifdef STM32_HID_WAKE_STANDALONE
  if (edge) queue_movement(now);
#endif
  if (pending && (uint32_t)(now - request_at) >= WAKE_WINDOW_MS)
  {
    pending = 0U;
  }

  uint8_t movement_due = enabled && pending && (pending == WAKE_REPORT_COUNT ||
                                     (uint32_t)(now - last_movement) >= movement_gaps[WAKE_REPORT_COUNT - pending]);
  if (!resume_active && dev->dev_state == USBD_STATE_CONFIGURED && !tx_busy &&
      (movement_due || (idle_rate && (uint32_t)(now - last_report) >= 4U * idle_rate)))
  {
    uint8_t *report = movement_due ? wake_report : neutral_report;
    if (USBD_LL_Transmit(dev, HID_WAKE_EP_IN, report, REPORT_SIZE) == USBD_OK)
    {
      tx_busy = 1U;
      wake_in_flight = movement_due;
      if (movement_due)
      {
        pending--;
        last_movement = now;
      }
      last_report = now;
    }
  }
  /* A report queued just before suspend may not yet have been polled. It also
   * counts as a fresh wake request until acknowledged or the window expires. */
  else if (enabled && (pending || (wake_in_flight && (uint32_t)(now - last_report) < WAKE_WINDOW_MS)) &&
           !resume_active && !resume_sent && dev->dev_remote_wakeup &&
           dev->dev_state == USBD_STATE_SUSPENDED && dev->dev_old_state == USBD_STATE_CONFIGURED &&
           (uint32_t)(now - suspended_at) >= RESUME_WAIT_MS)
  {
    /* STM32F103 FS device cell: leave macrocell low power before asserting RESUME. */
    PCD_HandleTypeDef *pcd = dev->pData;
    if ((pcd->Instance->ISTR & (USB_ISTR_WKUP | USB_ISTR_RESET)) == 0U)
    {
      pcd->Instance->CNTR &= (uint16_t)~USB_CNTR_LP_MODE;
      pcd->Instance->CNTR &= (uint16_t)~USB_CNTR_FSUSP;
      HAL_PCD_ActivateRemoteWakeup(pcd);
      resume_active = resume_sent = 1U;
      resume_at = now;
    }
  }
  __set_PRIMASK(primask);
}
