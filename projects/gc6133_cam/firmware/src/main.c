#include "cw32l010.h"
#include "cw32l010_gpio.h"
#include "cw32l010_sysctrl.h"
#include "cw32l010_systick.h"
#include "cam_config.h"

void assert_failed(uint8_t *file, uint32_t line)
{
    (void)file;
    (void)line;
    while (1) {
    }
}

static void SystemClock_Config_48MHz(void)
{
    SYSCTRL_HSI_Enable(SYSCTRL_HSIOSC_DIV1);
    SYSCTRL_SYSCLKSource_Config(SYSCTRL_SYSCLKSRC_HSI);
    SystemCoreClockUpdate();
    InitTick(HCLK_FREQ);
}

int main(void)
{
    SystemClock_Config_48MHz();

    /* TODO:
     * 1. MCO (PB03) 输出 6MHz MCLK
     * 2. PWDN (PA06) 上电时序
     * 3. I2C1 (PB00/PB01) 校验 0xF0 == 0xBA 并下发 GC6133 初始化表
     * 4. SPI1 Slave (PA04/PA05) 逐行接收并通过 UART1 (PA01) 上传 PC
     */
    while (1) {
        SysTickDelay(500);
    }
}
