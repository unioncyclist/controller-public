#ifndef USBD_COMPOSITE_H
#define USBD_COMPOSITE_H

#include "usbd_def.h"

#ifndef STM32_HID_WAKE_STANDALONE
extern USBD_ClassTypeDef USBD_Composite;

/* Called for every SETUP, including those consumed by the ST core. Returns
 * false after stalling an invalid endpoint-recipient request. */
uint8_t usbd_composite_begin_setup(USBD_HandleTypeDef *dev, uint8_t *setup);
#endif

#endif
