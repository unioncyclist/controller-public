/* Host integration of the composite class with the USB class/EP0 boundaries. */
#include <assert.h>
#include <string.h>
#include "usbd_composite.h"
#include "usbd_cdc.h"
#include "hid_wake.h"
#include "usbd_core.h"

static USBD_CDC_HandleTypeDef cdc_state;
static unsigned stalls, cdc_requests, hid_requests, cdc_rx_ready, cdc_in, hid_in, cdc_out;
static uint32_t ep0_received = 7;
static uint16_t ep0_reply_length;
static uint8_t ep0_reply[8];
static uint8_t user_state;


void USBD_CtlError(USBD_HandleTypeDef *dev, USBD_SetupReqTypedef *req)
{
  (void)dev;
  (void)req;
  ++stalls;
}

USBD_StatusTypeDef USBD_CtlSendData(USBD_HandleTypeDef *dev, uint8_t *buf, uint16_t len)
{
  (void)dev;
  assert(len <= sizeof(ep0_reply));
  memcpy(ep0_reply, buf, len);
  ep0_reply_length = len;
  return USBD_OK;
}

uint32_t USBD_LL_GetRxDataSize(USBD_HandleTypeDef *dev, uint8_t ep)
{
  (void)dev;
  assert(ep == 0);
  return ep0_received;
}

static uint8_t cdc_init(USBD_HandleTypeDef *dev, uint8_t cfg)
{
  assert(cfg == 1 && dev->pUserData == &user_state);
  dev->pClassData = &cdc_state;
  return USBD_OK;
}

static uint8_t cdc_deinit(USBD_HandleTypeDef *dev, uint8_t cfg)
{
  assert(cfg == 1 && dev->pClassData == &cdc_state && dev->pUserData == &user_state);
  dev->pClassData = NULL;
  return USBD_OK;
}

static uint8_t hid_init(USBD_HandleTypeDef *dev, uint8_t cfg)
{
  assert(cfg == 1 && dev->pClassData == &cdc_state && dev->pUserData == &user_state);
  return USBD_OK;
}

static uint8_t cdc_setup(USBD_HandleTypeDef *dev, USBD_SetupReqTypedef *req)
{
  assert(dev->pClassData == &cdc_state && dev->pUserData == &user_state);
  assert(req->wIndex == 0 && req->wLength <= 7);
  cdc_requests++;
  if (req->bRequest == CDC_SET_LINE_CODING)
  {
    cdc_state.CmdOpCode = req->bRequest;
    cdc_state.CmdLength = (uint8_t)req->wLength;
  }
  return USBD_OK;
}

static uint8_t hid_setup(USBD_HandleTypeDef *dev, USBD_SetupReqTypedef *req)
{
  assert(dev->pClassData == &cdc_state && dev->pUserData == &user_state);
  assert(req->wIndex == 2);
  hid_requests++;
  return USBD_OK;
}

static uint8_t cdc_ep0_rx_ready(USBD_HandleTypeDef *dev)
{
  assert(dev->pClassData == &cdc_state && cdc_state.CmdOpCode == CDC_SET_LINE_CODING);
  assert(cdc_state.CmdLength == 7);
  cdc_state.CmdOpCode = 0xFF;
  cdc_rx_ready++;
  return USBD_OK;
}

static uint8_t cdc_data_in(USBD_HandleTypeDef *dev, uint8_t ep)
{
  assert(dev->pClassData == &cdc_state && ep == 1);
  cdc_in++;
  return USBD_OK;
}

static uint8_t cdc_data_out(USBD_HandleTypeDef *dev, uint8_t ep)
{
  assert(dev->pClassData == &cdc_state && ep == 1);
  cdc_out++;
  return USBD_OK;
}

static uint8_t hid_data_in(USBD_HandleTypeDef *dev, uint8_t ep)
{
  assert(dev->pClassData == &cdc_state && ep == 3);
  hid_in++;
  return USBD_OK;
}

USBD_ClassTypeDef USBD_CDC = {
  .Init = cdc_init, .DeInit = cdc_deinit, .Setup = cdc_setup,
  .DataIn = cdc_data_in, .DataOut = cdc_data_out, .EP0_RxReady = cdc_ep0_rx_ready,
};
USBD_ClassTypeDef HidWakeClass = {
  .Init = hid_init, .DeInit = hid_init, .Setup = hid_setup, .DataIn = hid_data_in,
};

static uint8_t begin_setup(USBD_HandleTypeDef *dev, USBD_SetupReqTypedef req)
{
  uint8_t raw[8] = {req.bmRequest, req.bRequest, LOBYTE(req.wValue), HIBYTE(req.wValue),
                    LOBYTE(req.wIndex), HIBYTE(req.wIndex), LOBYTE(req.wLength), HIBYTE(req.wLength)};
  return usbd_composite_begin_setup(dev, raw);
}

static uint8_t setup(USBD_HandleTypeDef *dev, USBD_SetupReqTypedef req)
{
  if (!begin_setup(dev, req)) return USBD_FAIL;
  return USBD_Composite.Setup(dev, &req);
}

int main(void)
{
  USBD_HandleTypeDef dev = {.pUserData = &user_state, .dev_state = USBD_STATE_CONFIGURED};
  const USBD_SetupReqTypedef set_line = {0x21, 0x20, 0, 0, 7};
  assert(USBD_Composite.Init(&dev, 1) == USBD_OK);
  assert(dev.pClassData == &cdc_state && dev.pUserData == &user_state);

  assert(setup(&dev, (USBD_SetupReqTypedef){0xA1, 0x21, 0, 0, 65535}) == USBD_FAIL);
  assert(setup(&dev, (USBD_SetupReqTypedef){0xA1, 0x21, 0, 1, 7}) == USBD_FAIL);
  assert(setup(&dev, (USBD_SetupReqTypedef){0x21, 0x20, 0, 0x100, 7}) == USBD_FAIL);
  assert(setup(&dev, (USBD_SetupReqTypedef){0x22, 0x20, 0, 0x01, 7}) == USBD_FAIL);
  assert(setup(&dev, (USBD_SetupReqTypedef){0xA2, 0x01, 0x0100, 0x83, 3}) == USBD_FAIL);
  assert(stalls == 5 && cdc_requests == 0 && hid_requests == 0);
  const USBD_SetupReqTypedef get_line = {0xA1, 0x21, 0, 0, 7};
  const uint8_t initial_line[] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};
  assert(setup(&dev, get_line) == USBD_OK);
  assert(ep0_reply_length == 7 && memcmp(ep0_reply, initial_line, 7) == 0);
  assert(setup(&dev, (USBD_SetupReqTypedef){0x21, 0x22, 3, 0, 0}) == USBD_OK);

  /* Endpoint-standard requests stay in ST core, but malformed addresses
   * (including the reserved bits ST masks inconsistently) never get there. */
  assert(begin_setup(&dev, (USBD_SetupReqTypedef){0x82, 0x00, 0, 0x83, 2}));
  assert(begin_setup(&dev, (USBD_SetupReqTypedef){0x02, 0x01, 0, 0x01, 0}));
  assert(!begin_setup(&dev, (USBD_SetupReqTypedef){0x82, 0x00, 0, 0x93, 2}));
  assert(!begin_setup(&dev, (USBD_SetupReqTypedef){0x02, 0x03, 0, 0x13, 0}));
  assert(!begin_setup(&dev, (USBD_SetupReqTypedef){0x02, 0x01, 0, 0x180, 0}));
  assert(!begin_setup(&dev, (USBD_SetupReqTypedef){0x02, 0x00, 0, 0x83, 2}));

  assert(setup(&dev, set_line) == USBD_OK);
  assert(setup(&dev, (USBD_SetupReqTypedef){0x81, 0x06, 0x2200, 2, 50}) == USBD_OK);
  assert(hid_requests == 1);
  USBD_Composite.EP0_RxReady(&dev);
  assert(cdc_rx_ready == 0);
  assert(setup(&dev, set_line) == USBD_OK);
  assert(begin_setup(&dev, (USBD_SetupReqTypedef){0x80, 0x06, 0x0100, 0, 18}));
  USBD_Composite.EP0_RxReady(&dev);
  assert(cdc_rx_ready == 0);
  assert(setup(&dev, set_line) == USBD_OK);
  ep0_received = 6;
  USBD_Composite.EP0_RxReady(&dev);
  assert(cdc_rx_ready == 0);
  ep0_received = 7;
  const uint8_t updated_line[] = {0x80, 0x25, 0x00, 0x00, 0, 0, 8};
  assert(setup(&dev, set_line) == USBD_OK);
  memcpy(cdc_state.data, updated_line, sizeof(updated_line));
  USBD_Composite.EP0_RxReady(&dev);
  USBD_Composite.EP0_RxReady(&dev);
  assert(cdc_rx_ready == 1);
  assert(setup(&dev, get_line) == USBD_OK);
  assert(ep0_reply_length == 7 && memcmp(ep0_reply, updated_line, 7) == 0);

  assert(setup(&dev, (USBD_SetupReqTypedef){0x81, 0x0A, 0, 1, 1}) == USBD_OK);
  assert(ep0_reply_length == 1 && ep0_reply[0] == 0);
  assert(setup(&dev, (USBD_SetupReqTypedef){0x81, 0x00, 0, 0, 2}) == USBD_OK);
  assert(ep0_reply_length == 2 && ep0_reply[0] == 0 && ep0_reply[1] == 0);

  for (uint8_t ep = 0; ep <= 4; ++ep)
  {
    USBD_Composite.DataIn(&dev, ep);
    USBD_Composite.DataOut(&dev, ep);
  }
  assert(cdc_in == 1 && hid_in == 1 && cdc_out == 1);
  assert(USBD_Composite.DeInit(&dev, 1) == USBD_OK && dev.pClassData == NULL);
  assert(dev.pUserData == &user_state);

  const uint8_t hid_suffix[] = {9, 4, 2, 0, 1, 3, 1, 2, 0,
      9, 0x21, 0x11, 0x01, 0, 1, 0x22, 50, 0, 7, 5, 0x83, 3, 3, 0, 10};
  const uint8_t header_and_iad[] = {9, 2, 100, 0, 3, 1, 0, 0xA0, 50,
      8, 0x0B, 0, 2, 2, 2, 1, 0};
  uint16_t len = 0;
  const uint8_t *desc = USBD_Composite.GetFSConfigDescriptor(&len);
  assert(len == 100 && memcmp(desc, header_and_iad, sizeof(header_and_iad)) == 0);
  assert(memcmp(desc + len - sizeof(hid_suffix), hid_suffix, sizeof(hid_suffix)) == 0);
  return 0;
}
