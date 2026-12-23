#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hid_wake.h"
#include "usbd_core.h"
#include "usbd_ctlreq.h"
#include "usbd_ioreq.h"

static USB_TypeDef registers;
static PCD_HandleTypeDef pcd = {&registers};
static USBD_HandleTypeDef dev = {.pData = &pcd};
static uint32_t clock_ms, irq_mask;
static unsigned reports, pulses, stalls;
static uint8_t suspend_just_before_lock;
static uint8_t last_report[3];
static uint16_t ctrl_len;
static uint8_t *ctrl;

uint32_t HAL_GetTick(void) { return clock_ms; }
uint32_t __get_PRIMASK(void) { return irq_mask; }
void __disable_irq(void)
{
  if (suspend_just_before_lock)
  {
    suspend_just_before_lock = 0U;
    ++clock_ms;
    hid_wake_on_suspend(&dev);
  }
  irq_mask = 1U;
}
void __set_PRIMASK(uint32_t mask) { irq_mask = mask; }
int HAL_PCD_ActivateRemoteWakeup(PCD_HandleTypeDef *p)
{
  assert(!((p->Instance->CNTR) & (USB_CNTR_LP_MODE | USB_CNTR_FSUSP)));
  ++pulses;
  p->Instance->CNTR |= USB_CNTR_RESUME;
  return 0;
}
int HAL_PCD_DeActivateRemoteWakeup(PCD_HandleTypeDef *p)
{
  p->Instance->CNTR &= (uint16_t)~USB_CNTR_RESUME;
  return 0;
}
USBD_StatusTypeDef USBD_LL_Suspend(USBD_HandleTypeDef *p)
{
  p->dev_old_state = p->dev_state;
  p->dev_state = USBD_STATE_SUSPENDED;
  registers.CNTR |= USB_CNTR_LP_MODE | USB_CNTR_FSUSP;
  return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_OpenEP(USBD_HandleTypeDef *p, uint8_t ep, uint8_t type, uint16_t size)
{
  assert(p == &dev && ep == HID_WAKE_EP_IN && type == USBD_EP_TYPE_INTR && size == 3);
  return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_CloseEP(USBD_HandleTypeDef *p, uint8_t ep)
{
  assert(p == &dev && ep == HID_WAKE_EP_IN);
  return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_Transmit(USBD_HandleTypeDef *p, uint8_t ep, uint8_t *data, uint16_t size)
{
  assert(irq_mask && p->dev_state == USBD_STATE_CONFIGURED && ep == HID_WAKE_EP_IN && size == 3);
  memcpy(last_report, data, size);
  ++reports;
  return USBD_OK;
}
USBD_StatusTypeDef USBD_CtlSendData(USBD_HandleTypeDef *p, uint8_t *data, uint16_t size)
{
  assert(p == &dev);
  ctrl_len = (uint16_t)size;
  ctrl = data;
  return USBD_OK;
}
void USBD_CtlError(USBD_HandleTypeDef *p, USBD_SetupReqTypedef *req)
{
  assert(p == &dev && req != NULL);
  ++stalls;
}
void USBD_GetString(uint8_t *text, uint8_t *desc, uint16_t *len)
{
  size_t count = strlen((char *)text);
  *len = (uint16_t)(2U * count + 2U);
  desc[0] = (uint8_t)*len;
  desc[1] = 3;
  for (size_t i = 0; i < count; i++) { desc[2U + 2U*i] = text[i]; desc[3U + 2U*i] = 0; }
}

static void poll_at(uint32_t time, uint8_t input)
{
  clock_ms = time;
  hid_wake_tick(&dev);
  hid_wake_poll(&dev, input);
  assert(!irq_mask);
}

#ifndef STM32_HID_WAKE_STANDALONE
int main(void)
{
  uint32_t cdc_state = 0x1234U;
  dev.pClassData = &cdc_state;
  assert(HidWakeClass.Init(&dev, 1U) == USBD_OK);
  assert(dev.pClassData == &cdc_state);
  dev.dev_state = USBD_STATE_CONFIGURED;
  USBD_SetupReqTypedef req = {0x81, 0x06, 0x2200, HID_WAKE_INTERFACE, 64};
  assert(HidWakeClass.Setup(&dev, &req) == USBD_OK && ctrl_len == 50U && ctrl[0] == 0x05);
  for (uint32_t i = 0; i < 20; i++) poll_at(i, 1);
  assert(reports == 0); /* Composite does not sample the standalone pin. */
  hid_wake_start(&dev);
  poll_at(20, 0);
  assert(reports == 1 && last_report[0] == 0 && last_report[1] == 1);
  HidWakeClass.DataIn(&dev, HID_WAKE_EP_IN & 0x0F);
  hid_wake_cancel();
  poll_at(1000, 0);
  assert(reports == 1);
  hid_wake_on_suspend(&dev);
  dev.dev_remote_wakeup = 1;
  hid_wake_start(&dev);
  poll_at(1006, 0);
  assert(pulses == 1 && (registers.CNTR & USB_CNTR_RESUME));
  clock_ms = 1016;
  hid_wake_tick(&dev); /* Does not depend on a timely panel main loop. */
  assert(!(registers.CNTR & USB_CNTR_RESUME) && reports == 1);
  HidWakeClass.DeInit(&dev, 0U);
  assert(dev.pClassData == &cdc_state);
  puts("Composite HID routing, explicit start/cancel, reset isolation and SysTick pulse: OK");
  return 0;
}
#else
int main(void)
{
  uint16_t len = 0U;
  uint8_t *cfg = HidWakeClass.GetFSConfigDescriptor(&len);
  assert(len == 34 && cfg[2] == len && cfg[4] == 1 && cfg[7] == 0xA0);
  assert(cfg[14] == 3 && cfg[15] == 1 && cfg[16] == 2 && cfg[29] == 0x81 && cfg[31] == 3);
  uint8_t *dd = HidWakeDescriptors.GetDeviceDescriptor(USBD_SPEED_FULL, &len);
  assert(len == 18 && dd[15] == USBD_IDX_PRODUCT_STR);
  assert(HidWakeClass.Init(&dev, 1U) == USBD_OK);
  dev.dev_state = USBD_STATE_CONFIGURED;
  USBD_SetupReqTypedef req = {0x81, 0x06, 0x2200, 0, 64};
  assert(HidWakeClass.Setup(&dev, &req) == USBD_OK);
  assert(ctrl_len == cfg[25] && ctrl[0] == 0x05 && ctrl[ctrl_len-1] == 0xC0);
  req.wIndex = 1;
  assert(HidWakeClass.Setup(&dev, &req) == USBD_FAIL && stalls == 1);

  poll_at(0, 1); poll_at(20, 1); /* Boot held low, no actuation. */
  poll_at(21, 0); poll_at(31, 0);
  poll_at(32, 1); poll_at(37, 0); /* Bounce, not yet stable. */
  assert(reports == 0);
  poll_at(50, 1); poll_at(60, 1); poll_at(100, 1);
  assert(reports == 1 && last_report[0] == 0 && last_report[1] == 1 && last_report[2] == 0);
  HidWakeClass.DataIn(&dev, 1);
  poll_at(101, 0); poll_at(111, 0);

  /* Host disallowed wake: no pulse, no report while suspended, no stale replay after expiry. */
  hid_wake_on_suspend(&dev);
  poll_at(112, 1); poll_at(122, 1); poll_at(5122, 1);
  assert(pulses == 0 && reports == 1);
  dev.dev_state = USBD_STATE_CONFIGURED;
  poll_at(5123, 0); poll_at(5133, 0);
  assert(reports == 1);

  /* Trigger and suspend overlap: wait for the guard, drive K once, then wait for host. */
  dev.dev_remote_wakeup = 1;
  poll_at(5134, 1);
  suspend_just_before_lock = 1;
  poll_at(5144, 1); assert(pulses == 0); /* ISR timestamp is now 2145. */
  poll_at(5150, 1); assert(pulses == 0);
  poll_at(5151, 1); assert(pulses == 1 && (registers.CNTR & USB_CNTR_RESUME));
  poll_at(5160, 1); assert(registers.CNTR & USB_CNTR_RESUME);
  poll_at(5161, 1); assert(!(registers.CNTR & USB_CNTR_RESUME));
  poll_at(5162, 1); assert(reports == 1 && pulses == 1);
  dev.dev_state = USBD_STATE_CONFIGURED;
  poll_at(5163, 1); poll_at(5200, 1);
  assert(reports == 2 && last_report[1] == 1);
  HidWakeClass.DataIn(&dev, 1);

  /* Idle repeats are neutral; reset drops pending input and host wake permission. */
  req = (USBD_SetupReqTypedef){0x21, 0x0A, 0x0100, 0, 0};
  assert(HidWakeClass.Setup(&dev, &req) == USBD_OK);
  poll_at(5201, 0); poll_at(5211, 0);
  assert(reports == 3 && last_report[0] == 0 && last_report[1] == 0 && last_report[2] == 0);
  hid_wake_on_suspend(&dev);
  poll_at(5212, 1); poll_at(5222, 1);
  assert(pulses == 2 && (registers.CNTR & USB_CNTR_RESUME));
  HidWakeClass.DeInit(&dev, 0);
  assert(dev.pClassData == NULL && dev.dev_remote_wakeup == 0 && !(registers.CNTR & USB_CNTR_RESUME));
  HidWakeClass.Init(&dev, 1);
  dev.dev_state = USBD_STATE_CONFIGURED;
  poll_at(5300, 1);
  assert(reports == 3 && pulses == 2);
  /* A queued but unacknowledged movement still wakes the bus on suspend. */
  poll_at(5301, 0); poll_at(5311, 0);
  poll_at(5312, 1); poll_at(5322, 1);
  assert(reports == 4);
  dev.dev_remote_wakeup = 1U;
  hid_wake_on_suspend(&dev);
  poll_at(5328, 1);
  assert(reports == 4 && pulses == 3);
#ifdef STM32_HID_WAKE_PANEL_BUTTON
  /* Resume with the first report already queued. Follow-ups wait for both
   * endpoint completion and spacing. Continuing to hold never re-arms. */
  poll_at(5338, 1);
  dev.dev_state = USBD_STATE_CONFIGURED;
  poll_at(5422, 1); assert(reports == 4); /* Endpoint still busy. */
  HidWakeClass.DataIn(&dev, 1);
  poll_at(5423, 1); assert(reports == 5 && last_report[1] == 1);
  HidWakeClass.DataIn(&dev, 1);
  poll_at(5522, 1); assert(reports == 5);
  poll_at(5523, 1); assert(reports == 6 && last_report[1] == 1);
  HidWakeClass.DataIn(&dev, 1);
  poll_at(6522, 1); assert(reports == 6);
  poll_at(6523, 1); assert(reports == 7 && last_report[1] == 1);
  HidWakeClass.DataIn(&dev, 1);
  poll_at(8322, 1); assert(reports == 7);
  poll_at(8323, 1); assert(reports == 8 && last_report[1] == 1);
  HidWakeClass.DataIn(&dev, 1);
  poll_at(12000, 1); assert(reports == 8);
#else
  poll_at(5338, 1);
  dev.dev_state = USBD_STATE_CONFIGURED;
  HidWakeClass.DataIn(&dev, 1);
  poll_at(5623, 1); assert(reports == 4);
#endif
  puts("HID descriptors, debounce, report count/spacing, suspend/resume and reset: OK");
  return 0;
}
#endif
