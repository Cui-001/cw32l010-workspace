#ifndef __CAM_CONFIG_H
#define __CAM_CONFIG_H

#include "cw32l010.h"

/* 系统时钟：HSI 48MHz */
#define HCLK_FREQ               48000000UL

/* GC6133 I2C 7位从机地址 (写 0x80 / 读 0x81) */
#define GC6133_I2C_ADDR_7B      0x40
#define GC6133_CHIP_ID          0xBA

/* QFN20 硬件引脚分配 (2.8V 供电直连)
 *   SCLK -> PA05 (AF3 SPI1_SCK)
 *   SDO  -> PA04 (AF3 SPI1_MOSI, 1Line RxOnly)
 *   MCLK -> PB03 (AF4 MCO_OUT)
 *   SDA  -> PB00 (AF4 I2C1_SDA)
 *   SCL  -> PB01 (AF4 I2C1_SCL)
 *   PWDN -> PA06 (GPIO Output)
 *   TXD  -> PA01 (AF1 UART1_TXD)
 *   RXD  -> PA00 (AF1 UART1_RXD)
 */
#define CAM_PWDN_HIGH()         PA06_SETHIGH()
#define CAM_PWDN_LOW()          PA06_SETLOW()

#define CAM_UART_BAUD           2000000UL

#endif /* __CAM_CONFIG_H */
