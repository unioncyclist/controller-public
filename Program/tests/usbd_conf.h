/* Host-only stand-in for HAL/CMSIS. USB types and constants come from ST core. */
#ifndef TESTS_USBD_CONF_H
#define TESTS_USBD_CONF_H
#include <stdint.h>
#include <stddef.h>
#define __IO volatile
#define USB_CNTR_LP_MODE 0x04U
#define USB_CNTR_FSUSP   0x08U
#define USB_CNTR_RESUME  0x10U
#define USB_ISTR_RESET   0x0400U
#define USB_ISTR_WKUP    0x1000U

typedef struct { uint16_t CNTR, ISTR; } USB_TypeDef;
typedef struct { USB_TypeDef *Instance; } PCD_HandleTypeDef;
uint32_t HAL_GetTick(void);
int HAL_PCD_ActivateRemoteWakeup(PCD_HandleTypeDef *pcd);
int HAL_PCD_DeActivateRemoteWakeup(PCD_HandleTypeDef *pcd);
uint32_t __get_PRIMASK(void);
void __disable_irq(void);
void __set_PRIMASK(uint32_t mask);
#endif
