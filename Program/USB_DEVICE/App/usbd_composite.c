#include "usbd_composite.h"

#ifndef STM32_HID_WAKE_STANDALONE
#include <string.h>
#include "hid_wake.h"
#include "usbd_cdc.h"
#include "usbd_core.h"
#include "usbd_ctlreq.h"
#include "usbd_ioreq.h"

#define CDC_CONTROL_IFACE 0U
#define CDC_DATA_IFACE    1U
#define LINE_CODING_SIZE  7U
#define COMPOSITE_CONFIG_SIZE (USB_CDC_CONFIG_DESC_SIZ + 8U + 25U)

static uint8_t config_desc[] = {
  9, USB_DESC_TYPE_CONFIGURATION, LOBYTE(COMPOSITE_CONFIG_SIZE), HIBYTE(COMPOSITE_CONFIG_SIZE),
     3, 1, 0, 0xA0, 50, /* Bus-powered, remote wake, 100 mA */
  8, 0x0B, CDC_CONTROL_IFACE, 2, 2, 2, 1, 0, /* CDC IAD */
  9, USB_DESC_TYPE_INTERFACE, CDC_CONTROL_IFACE, 0, 1, 2, 2, 1, 0,
  5, 0x24, 0, 0x10, 0x01,                  /* CDC header, version 1.10 */
  5, 0x24, 1, 0, CDC_DATA_IFACE,            /* Call management */
  4, 0x24, 2, 0x02,                        /* ACM: line coding and control line state */
  5, 0x24, 6, CDC_CONTROL_IFACE, CDC_DATA_IFACE, /* CDC union */
  7, USB_DESC_TYPE_ENDPOINT, CDC_CMD_EP, 3, LOBYTE(CDC_CMD_PACKET_SIZE),
     HIBYTE(CDC_CMD_PACKET_SIZE), CDC_FS_BINTERVAL,
  9, USB_DESC_TYPE_INTERFACE, CDC_DATA_IFACE, 0, 2, 0x0A, 0, 0, 0,
  7, USB_DESC_TYPE_ENDPOINT, CDC_OUT_EP, 2, LOBYTE(CDC_DATA_FS_OUT_PACKET_SIZE),
     HIBYTE(CDC_DATA_FS_OUT_PACKET_SIZE), 0,
  7, USB_DESC_TYPE_ENDPOINT, CDC_IN_EP, 2, LOBYTE(CDC_DATA_FS_IN_PACKET_SIZE),
     HIBYTE(CDC_DATA_FS_IN_PACKET_SIZE), 0,
  9, USB_DESC_TYPE_INTERFACE, HID_WAKE_INTERFACE, 0, 1, 3, 1, 2, 0,
  9, 0x21, 0x11, 0x01, 0, 1, 0x22, LOBYTE(HID_WAKE_REPORT_DESC_SIZE), HIBYTE(HID_WAKE_REPORT_DESC_SIZE),
  7, USB_DESC_TYPE_ENDPOINT, HID_WAKE_EP_IN, 3, LOBYTE(HID_WAKE_REPORT_SIZE), HIBYTE(HID_WAKE_REPORT_SIZE), 10,
};
_Static_assert(sizeof(config_desc) == COMPOSITE_CONFIG_SIZE, "composite configuration length");

/* F103 PMA writes halfwords, so allow one padding byte for a 7-byte reply. */
static uint8_t line_coding[LINE_CODING_SIZE + 1U];
static uint8_t zero_reply[2];

static uint8_t reject(USBD_HandleTypeDef *dev, USBD_SetupReqTypedef *req)
{
  dev->ep0_state = USBD_EP0_STALL;
  USBD_CtlError(dev, req);
  return USBD_FAIL;
}

static void clear_cdc_command(USBD_HandleTypeDef *dev)
{
  USBD_CDC_HandleTypeDef *cdc = dev->pClassData;
  if (cdc != NULL)
  {
    cdc->CmdOpCode = 0xFFU;
    cdc->CmdLength = 0U;
  }
}

uint8_t usbd_composite_begin_setup(USBD_HandleTypeDef *dev, uint8_t *setup)
{
  /* USB defines each new SETUP as an abort of the previous control transfer,
     even if ST handles the request without calling this class's Setup. */
  clear_cdc_command(dev);
  const uint8_t type = setup[0];
  const uint8_t request = setup[1];
  const uint16_t value = SWAPBYTE(setup + 2);
  const uint16_t index = SWAPBYTE(setup + 4);
  const uint16_t length = SWAPBYTE(setup + 6);
  if ((type & 0x1FU) == USB_REQ_RECIPIENT_ENDPOINT)
  {
    const uint8_t configured = dev->dev_state == USBD_STATE_CONFIGURED;
    const uint8_t ep0 = index == 0U || index == 0x80U;
    const uint8_t function_ep = index == CDC_IN_EP || index == CDC_OUT_EP ||
                                index == CDC_CMD_EP || index == HID_WAKE_EP_IN;
    if (value != USB_FEATURE_EP_HALT ||
        !((type == 0x82U && request == USB_REQ_GET_STATUS && length == 2U &&
           ((ep0 && (configured || dev->dev_state == USBD_STATE_ADDRESSED)) ||
            (configured && function_ep))) ||
          (type == 0x02U && configured && function_ep && length == 0U &&
           (request == USB_REQ_SET_FEATURE || request == USB_REQ_CLEAR_FEATURE))))
    {
      goto stall;
    }
  }
  else if ((type & 0x7FU) == 0U &&
           (request == USB_REQ_SET_FEATURE || request == USB_REQ_CLEAR_FEATURE))
  {
    if (type != 0U || value != USB_FEATURE_REMOTE_WAKEUP || index != 0U || length != 0U ||
        dev->dev_state != USBD_STATE_CONFIGURED)
    {
      goto stall;
    }
  }
  return 1U;

stall:
  dev->request = (USBD_SetupReqTypedef){type, request, value, index, length};
  reject(dev, &dev->request);
  return 0U;
}

static uint8_t composite_init(USBD_HandleTypeDef *dev, uint8_t config)
{
  uint8_t status = USBD_CDC.Init(dev, config);
  if (status != USBD_OK)
  {
    USBD_CDC.DeInit(dev, config);
    return status;
  }
  clear_cdc_command(dev);
  /* Start at 115200 baud, one stop bit, no parity, eight data bits. */
  const uint8_t initial[LINE_CODING_SIZE] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};
  memcpy(line_coding, initial, sizeof(initial));
  status = HidWakeClass.Init(dev, config);
  if (status != USBD_OK)
  {
    USBD_CDC.DeInit(dev, config);
  }
  return status;
}

static uint8_t composite_deinit(USBD_HandleTypeDef *dev, uint8_t config)
{
  if (dev->pClassData != NULL)
  {
    clear_cdc_command(dev);
    HidWakeClass.DeInit(dev, config);
    return USBD_CDC.DeInit(dev, config);
  }
  return USBD_OK;
}

static uint8_t composite_setup(USBD_HandleTypeDef *dev, USBD_SetupReqTypedef *req)
{
  if ((req->bmRequest & 0x1FU) != USB_REQ_RECIPIENT_INTERFACE)
    return reject(dev, req);

  if (req->wIndex == HID_WAKE_INTERFACE)
    return HidWakeClass.Setup(dev, req);

  if (dev->dev_state != USBD_STATE_CONFIGURED || dev->pClassData == NULL ||
      (req->wIndex != CDC_CONTROL_IFACE && req->wIndex != CDC_DATA_IFACE))
    return reject(dev, req);

  /* Both CDC interfaces have only alternate setting zero. Use persistent
     reply bytes; the legacy CDC Setup uses stack variables for these replies. */
  if (req->wValue == 0U)
  {
    if (req->bmRequest == 0x81U && req->bRequest == USB_REQ_GET_STATUS && req->wLength == 2U)
      return USBD_CtlSendData(dev, zero_reply, 2U);
    if (req->bmRequest == 0x81U && req->bRequest == USB_REQ_GET_INTERFACE && req->wLength == 1U)
      return USBD_CtlSendData(dev, zero_reply, 1U);
    if (req->bmRequest == 0x01U && req->bRequest == USB_REQ_SET_INTERFACE && req->wLength == 0U)
      return USBD_OK;
  }

  if (req->wIndex == CDC_CONTROL_IFACE)
  {
    /* The application CDC Control callback does not supply a line-coding
       reply. Maintain the seven bytes here and never expose the shared buffer. */
    if (req->bmRequest == 0xA1U && req->bRequest == CDC_GET_LINE_CODING &&
        req->wValue == 0U && req->wLength == LINE_CODING_SIZE)
      return USBD_CtlSendData(dev, line_coding, LINE_CODING_SIZE);
    if (req->bmRequest == 0x21U &&
        ((req->bRequest == CDC_SET_LINE_CODING && req->wValue == 0U && req->wLength == LINE_CODING_SIZE) ||
         (req->bRequest == CDC_SET_CONTROL_LINE_STATE && req->wValue <= 3U && req->wLength == 0U)))
      return USBD_CDC.Setup(dev, req);
  }
  return reject(dev, req);
}

static uint8_t composite_ep0_rx_ready(USBD_HandleTypeDef *dev)
{
  USBD_CDC_HandleTypeDef *cdc = dev->pClassData;
  if (cdc != NULL && cdc->CmdOpCode == CDC_SET_LINE_CODING && cdc->CmdLength == LINE_CODING_SIZE)
  {
    if (USBD_LL_GetRxDataSize(dev, 0U) != LINE_CODING_SIZE)
    {
      clear_cdc_command(dev);
      return USBD_FAIL;
    }
    memcpy(line_coding, cdc->data, LINE_CODING_SIZE);
    return USBD_CDC.EP0_RxReady(dev);
  }
  return USBD_OK;
}

static uint8_t composite_data_in(USBD_HandleTypeDef *dev, uint8_t epnum)
{
  if (epnum == (HID_WAKE_EP_IN & 0x0FU))
    return HidWakeClass.DataIn(dev, epnum);
  /* ST's CDC DataIn completes a bulk TX, not an interrupt notification.
     The panel never sends on CDC_CMD_EP; do not clear TxState on that pipe. */
  if (epnum == (CDC_IN_EP & 0x0FU) && dev->pClassData != NULL)
    return USBD_CDC.DataIn(dev, epnum);
  return USBD_OK;
}

static uint8_t composite_data_out(USBD_HandleTypeDef *dev, uint8_t epnum)
{
  if (epnum == (CDC_OUT_EP & 0x0FU) && dev->pClassData != NULL)
    return USBD_CDC.DataOut(dev, epnum);
  return USBD_OK;
}

static uint8_t *composite_config_descriptor(uint16_t *length)
{
  *length = sizeof(config_desc);
  return config_desc;
}

USBD_ClassTypeDef USBD_Composite = {
  .Init = composite_init,
  .DeInit = composite_deinit,
  .Setup = composite_setup,
  .EP0_RxReady = composite_ep0_rx_ready,
  .DataIn = composite_data_in,
  .DataOut = composite_data_out,
  .GetFSConfigDescriptor = composite_config_descriptor,
};
#endif
