/**
 * @file    lcd_panel.c
 * @brief   1.77" 128x160 TFT 驱动实现（GC9106 / GC9109NA，CW32L010, 4线SPI, 无DMA）
 *
 * 初始化序列：
 *   LCD_IC==1 照抄厂商 GC9109NA_INIT.txt，未做改动；
 *   LCD_IC==2 按 GC9106 datasheet 走最小初始化（实屏验证过）。
 *
 * 本文件由原工程 bsp/lcd_gc9109na.c 精简而来：
 *   去掉外挂 Flash 贴图（笔画动画用点表，不需要位图）、去掉 16x32 大字库，
 *   补上 1px 点/线/框与 LCD_DrawPointsRun。
 *
 * 【性能说明】
 *   CW32L010 没有 DMA，SPI 靠 CPU 写 DR 喂数据。而库函数 SPI_GetFlagStatus()
 *   是一次真实函数调用（BL/跳转/返回约 6~10 周期），放在每字节的热循环里开销很大。
 *   所以本文件的突发发送快路径直接读寄存器 (CW_SPI->ISR / CW_SPI->DR)，
 *   与库函数实现等价（库函数就是 `SPIx->ISR & SPI_FLAG`）。
 *   实测可用波特率：直接寄存器轮询下 12MHz 稳，24MHz 需实测。
 */
#include "lcd_panel.h"
#include "lcd_font.h"           /* 8x16 点阵字库 */

/* 参考：CW32L010 无 DMA，靠 CPU 喂数据，突发路径直接操作寄存器 */
#define SPI_TXE()        (CW_SPI->ISR & SPI_FLAG_TXE)
#define SPI_BUSY()       (CW_SPI->ISR & SPI_FLAG_BUSY)

/* SPI 标志位等待上限（安全网）：正常 12MHz 下一字节约 32 个 CPU 周期，
 * 100000 次轮询有数千倍余量，正常绝不触发；万一 SPI 模块状态异常也只是“弃等”
 * 继续走，不会无限自旋——宁可变花屏，也不让整机死住。 */
#define SPI_WAIT_GUARD   100000u

/* 行缓冲：128 像素 * 2 字节 = 256 字节。
 * 用于 RLE / 调色板解码，以及单色填充。4KB RAM 完全放得下。*/
static uint8_t  s_line[LCD_WIDTH * 2];

/* ==========================================================================
 * 底层收发
 * ========================================================================== */

static void lcd_spi_byte(uint8_t dat)
{
    uint32_t g = SPI_WAIT_GUARD;
    while (SPI_TXE() == 0) { if (--g == 0u) break; }   /* 等发送缓冲空（数据刚进移位寄存器） */
    CW_SPI->DR = dat;
    g = SPI_WAIT_GUARD;
    while (SPI_BUSY() != 0) { if (--g == 0u) break; }  /* 等字节彻底移出再返回：
                                           保证 DC 翻转 / CS 拉高都落在字节边界之后。
                                           否则 DC 在命令字节还在 SCLK 上移位时就被拉高，
                                           面板会把命令字节的一部分误读成数据，
                                           导致 0x11/0x29 等初始化命令全部失效 -> 屏黑 */
}

static void lcd_spi_burst(const uint8_t *buf, uint32_t len)
{
    while (len--) {
        uint32_t g = SPI_WAIT_GUARD;
        while (SPI_TXE() == 0) { if (--g == 0u) break; }
        CW_SPI->DR = *buf++;
    }
}

/* 等待最后一个字节真正移出（BUSY 清零），否则拉高 CS 会截断 */
static void lcd_spi_wait_idle(void)
{
    uint32_t g = SPI_WAIT_GUARD;
    while (SPI_TXE() == 0) { if (--g == 0u) break; }
    g = SPI_WAIT_GUARD;
    while (SPI_BUSY() != 0) { if (--g == 0u) break; }
}

/* ==========================================================================
 * 硬件初始化
 * ========================================================================== */

void LCD_HwInit(void)
{
    GPIO_InitTypeDef gpio = {0};
    SPI_InitTypeDef  spi  = {0};

    /* ---- 时钟：HSI 48MHz ---- */
    SYSCTRL_HSI_Enable(SYSCTRL_HSIOSC_DIV1);
    SystemCoreClockUpdate();
    SYSCTRL_AHBPeriphClk_Enable(SYSCTRL_AHB_PERIPH_GPIOA |
                                SYSCTRL_AHB_PERIPH_GPIOB, ENABLE);
    SYSCTRL_APBPeriphClk_Enable1(SYSCTRL_APB1_PERIPH_SPI, ENABLE);

    /* ---- GPIO ---- */
    /* SCK / MOSI / MISO 先配成推挽输出，再切复用 */
    gpio.IT   = GPIO_IT_NONE;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pins = GPIO_PIN_5;                       /* PA05 SCK  */
    GPIO_Init(CW_GPIOA, &gpio);
    gpio.Pins = GPIO_PIN_4;                       /* PA04 MOSI */
    GPIO_Init(CW_GPIOA, &gpio);
    gpio.Pins = GPIO_PIN_3;                       /* PA03 MISO */
    GPIO_Init(CW_GPIOA, &gpio);

    /* CS / DC / RST / BL 普通推挽输出 */
    gpio.Pins = GPIO_PIN_1;                       /* PB01 CS  */
    GPIO_Init(CW_GPIOB, &gpio);
    gpio.Pins = GPIO_PIN_0;                       /* PB00 DC  */
    GPIO_Init(CW_GPIOB, &gpio);
    gpio.Pins = GPIO_PIN_6;                       /* PB06 RST */
    GPIO_Init(CW_GPIOB, &gpio);
    gpio.Pins = GPIO_PIN_2;                       /* PB02 BL  */
    GPIO_Init(CW_GPIOB, &gpio);

    /* 切复用 */
    LCD_SCK_AF();
    LCD_SDA_AF();
#if (LCD_USE_EXT_FLASH)
    LCD_MISO_AF();
#endif

    /* 默认电平：CS 拉高、RST 拉高、DC 高、背光先关 */
    LCD_CS_HIGH();
    LCD_RST_HIGH();
    LCD_DC_DATA();
    LCD_BL_OFF();

    /* ---- SPI：主机 / 8bit / Mode3 / MSB / 软件NSS ---- */
    spi.SPI_Direction         = SPI_Direction_2Lines_FullDuplex;
    spi.SPI_Mode              = SPI_Mode_Master;
    spi.SPI_DataSize          = SPI_DataSize_8b;
    spi.SPI_CPOL              = SPI_CPOL_High;       /* 空闲高   -> Mode 3 */
    spi.SPI_CPHA              = SPI_CPHA_2Edge;      /* 第二个边沿采样    */
    spi.SPI_NSS               = SPI_NSS_Soft;
    spi.SPI_BaudRatePrescaler = LCD_SPI_PRESCALER;
    spi.SPI_FirstBit          = SPI_FirstBit_MSB;
    spi.SPI_Speed             = LCD_SPI_SPEED;

    /* 【唤醒必卡 根因修复】DeepSleep 会关闭 HSIOSC，SPI（时钟源自 HSI）随之失去
     * 时钟，模块内部状态（BUSY 标志 / 移位寄存器 / RX 缓冲）可能残留在"进行中"。
     * 唤醒后再走 SPI_Init 只是复用这份残留现场；而 spi_xfer / lcd_spi_byte 里等待
     * SPI_TXE()/SPI_BUSY() 的是“无超时死等”，一旦标志位卡住就永久自旋 → 表现为
     * “无论哪个页面，按键唤醒后整机卡死、按键无效”。
     * 这里先经 APBRST1 对 SPI 模块做一次硬件复位（等价于上电复位），再从复位态
     * 重新配置，彻底清掉残留状态，使唤醒路径与开机路径完全一致。 */
    SPI1_DeInit();
    SPI_Init(CW_SPI, &spi);
    SPI_Cmd(CW_SPI, ENABLE);
}

/* ==========================================================================
 * 基础写
 * ========================================================================== */

void LCD_WriteCmd(uint8_t cmd)
{
    LCD_DC_CMD();
    lcd_spi_byte(cmd);
    LCD_DC_DATA();                 /* 命令后默认切回数据，方便连续写数据 */
}

void LCD_WriteData8(uint8_t dat)
{
    lcd_spi_byte(dat);
}

void LCD_WriteDataBuf(const uint8_t *buf, uint32_t len)
{
    lcd_spi_burst(buf, len);
}

void LCD_WriteData16(uint16_t dat)
{
    lcd_spi_byte((uint8_t)(dat >> 8));    /* RGB565 高字节在前 */
    lcd_spi_byte((uint8_t)(dat & 0xFF));
}

/* ==========================================================================
 * 面板初始化
 *   LCD_IC == 1：序列来自厂商 GC9109NA_INIT.txt
 *   LCD_IC == 2：GC9106，按 datasheet 用户命令走最小初始化（本工程已在实屏验证过）
 * ========================================================================== */

void LCD_Init(void)
{
    LCD_CS_LOW();

#if (LCD_IC == 2)
    /* ---------------- GC9106 ---------------- */
    LCD_RST_HIGH(); LCD_DelayMs(10);
    LCD_RST_LOW();  LCD_DelayMs(20);
    LCD_RST_HIGH(); LCD_DelayMs(120);

    LCD_WriteCmd(0x01); LCD_DelayMs(150);            /* SWRESET */
    LCD_WriteCmd(0x11); LCD_DelayMs(150);            /* SLPOUT  */

    LCD_WriteCmd(0x3A); LCD_WriteData8(0x05);        /* COLMOD: RGB565 */
    LCD_WriteCmd(0x36); LCD_WriteData8(LCD_MADCTL);  /* MADCTL 方向    */

    /* ★ 反相命令必须在 NORON(0x13) 之后发，否则被静默丢弃
       （手册 20h/21h 的 Availability = "Normal Mode On, Idle Mode Off, Sleep Out"）。
       这块屏默认是负片，必须开反相才是正常颜色。 */
    LCD_WriteCmd(0x13); LCD_DelayMs(10);             /* NORON  */
    LCD_WriteCmd(0x21);                              /* INVON  */
    LCD_WriteCmd(0x29); LCD_DelayMs(100);            /* DISPON */
    LCD_WriteCmd(0x21);                              /* 再设一次 */

#else
    /* ---------------- GC9109NA ---------------- */
    /* ---- 硬件复位 ---- */
    LCD_RST_HIGH();
    LCD_DelayMs(100);
    LCD_RST_LOW();
    LCD_DelayMs(400);
    LCD_RST_HIGH();
    LCD_DelayMs(400);

    /* ---- 扩展命令页 ---- */
    LCD_WriteCmd(0xFE); LCD_WriteCmd(0xEF);
    LCD_WriteCmd(0x96); LCD_WriteData8(0x80);
    LCD_WriteCmd(0x97); LCD_WriteData8(0x01);
    LCD_WriteCmd(0x99); LCD_WriteData8(0x40);
    LCD_WriteCmd(0x9D); LCD_WriteData8(0x10);
    LCD_WriteCmd(0xA7); LCD_WriteData8(0x50);
    LCD_WriteCmd(0xA8); LCD_WriteData8(0x50);
    LCD_WriteCmd(0xBE); LCD_WriteData8(0x62);
    LCD_WriteCmd(0xA9); LCD_WriteData8(0x21); LCD_WriteData8(0x08);
    LCD_WriteCmd(0xEC); LCD_WriteData8(0x47);

    /* ---- Gamma ---- */
    LCD_WriteCmd(0xF0);
    LCD_WriteData8(0x0E); LCD_WriteData8(0x31); LCD_WriteData8(0x24); LCD_WriteData8(0x3F);
    LCD_WriteData8(0xBA); LCD_WriteData8(0x0C); LCD_WriteData8(0x0F); LCD_WriteData8(0x00);
    LCD_WriteData8(0x08); LCD_WriteData8(0x0F); LCD_WriteData8(0x0E); LCD_WriteData8(0x17);
    LCD_WriteData8(0x14); LCD_WriteData8(0x0F);

    LCD_WriteCmd(0xF1);
    LCD_WriteData8(0x1A); LCD_WriteData8(0x41); LCD_WriteData8(0x24); LCD_WriteData8(0x53);
    LCD_WriteData8(0xDA); LCD_WriteData8(0x28); LCD_WriteData8(0x2C); LCD_WriteData8(0x00);
    LCD_WriteData8(0x10); LCD_WriteData8(0x0E); LCD_WriteData8(0x0F); LCD_WriteData8(0x14);
    LCD_WriteData8(0x14); LCD_WriteData8(0x0F);

    /* ---- 显示参数 ---- */
    LCD_WriteCmd(0x35);                            /* Tearing Effect Line ON */
    LCD_WriteCmd(0x21);                            /* Display Inversion ON  */
    LCD_WriteCmd(0x3A); LCD_WriteData8(0x05);      /* 16bit/pixel = RGB565  */
    LCD_WriteCmd(0x36); LCD_WriteData8(LCD_MADCTL);/* 扫描方向              */

    /* ---- 退出扩展命令页 ---- */
    LCD_WriteCmd(0xFE); LCD_WriteCmd(0xFF);

    LCD_WriteCmd(0x11);                            /* Sleep Out */
    LCD_DelayMs(120);
    LCD_WriteCmd(0x29);                            /* Display ON */
#endif

    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

/* ==========================================================================
 * 窗口 / 填充
 * ========================================================================== */

void LCD_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    uint16_t xs = x0 + LCD_X_OFFSET;
    uint16_t xe = x1 + LCD_X_OFFSET;
    uint16_t ys = y0 + LCD_Y_OFFSET;
    uint16_t ye = y1 + LCD_Y_OFFSET;

    LCD_WriteCmd(0x2A);                            /* CASET */
    LCD_WriteData8((uint8_t)(xs >> 8)); LCD_WriteData8((uint8_t)xs);
    LCD_WriteData8((uint8_t)(xe >> 8)); LCD_WriteData8((uint8_t)xe);

    LCD_WriteCmd(0x2B);                            /* RASET */
    LCD_WriteData8((uint8_t)(ys >> 8)); LCD_WriteData8((uint8_t)ys);
    LCD_WriteData8((uint8_t)(ye >> 8)); LCD_WriteData8((uint8_t)ye);

    LCD_WriteCmd(0x2C);                            /* RAMWR */
}

void LCD_FillColor(uint16_t color)
{
    uint16_t i;

    LCD_CS_LOW();
    LCD_SetWindow(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1);

    for (i = 0; i < LCD_WIDTH; i++) {
        s_line[i * 2]     = (uint8_t)(color >> 8);
        s_line[i * 2 + 1] = (uint8_t)(color & 0xFF);
    }
    for (i = 0; i < LCD_HEIGHT; i++) {
        lcd_spi_burst(s_line, sizeof(s_line));
    }

    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

void LCD_Backlight(uint8_t on)
{
    if (on) { LCD_BL_ON(); } else { LCD_BL_OFF(); }
}

/** 进入休眠（关面板显示，进一步省电；退出后用 LCD_SleepOut 唤醒）
 *  ★★ 2026-12-02 修正：原来直接调 LCD_WriteCmd(0x10) 而没有拉低 CS ——
 *     CS 为高时面板忽略 SDA/SCL，这条命令等于没发，面板从来没真正休眠过。
 *     现在补上 CS 选通。 */
void LCD_SleepIn(void)
{
    LCD_CS_LOW();
    /* 先关显示(0x28)再睡(0x10)：只发 0x10 时有些面板的电荷泵不会立刻停，
       实测待机电流会偏高。两步都发是手册推荐做法。 */
    LCD_WriteCmd(0x28);   /* Display off */
    LCD_WriteCmd(0x10);   /* Sleep in    */
    lcd_spi_wait_idle();
    LCD_CS_HIGH();
    LCD_DelayMs(120);
}

/** 退出休眠：Sleep out -> 开显示（需等待面板稳定）
 *  同样必须拉低 CS；0x11 之后按手册要求等 120ms 再发 0x29。 */
void LCD_SleepOut(void)
{
    LCD_CS_LOW();
    LCD_WriteCmd(0x11);   /* Sleep out */
    lcd_spi_wait_idle();
    LCD_CS_HIGH();
    LCD_DelayMs(120);

    LCD_CS_LOW();
    LCD_WriteCmd(0x29);   /* Display on */
    lcd_spi_wait_idle();
    LCD_CS_HIGH();
    LCD_DelayMs(120);
}

/* ==========================================================================
 * 整屏 RGB565 原始数据（片内 Flash 单图，可选备用）
 * ========================================================================== */

void LCD_ShowImage565(const uint8_t *img)
{
    uint32_t remain = (uint32_t)LCD_WIDTH * LCD_HEIGHT * 2;

    LCD_CS_LOW();
    LCD_SetWindow(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1);

    /* 直接顺序读源头、顺序推 SPI，全程不占 RAM 缓冲区 */
    while (remain--) {
        uint32_t g = SPI_WAIT_GUARD;
        while (SPI_TXE() == 0) { if (--g == 0u) break; }
        CW_SPI->DR = *img++;
    }

    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}


void LCD_ShowImage565Rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                          const uint8_t *img){
    uint32_t remain = (uint32_t)w * h * 2;

    LCD_CS_LOW();
    LCD_SetWindow(x, y, x + w - 1, y + h - 1);
    while (remain--) {
        uint32_t g = SPI_WAIT_GUARD;
        while (SPI_TXE() == 0) { if (--g == 0u) break; }
        CW_SPI->DR = *img++;
    }
    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

/* ==========================================================================
 * 局部填充 / 文本（不占 RAM：复用 s_line 行缓冲）
 * ========================================================================== */

void LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if (w == 0u || h == 0u) return;
    uint16_t xe = x + w - 1u;
    uint16_t ye = y + h - 1u;
    if (x >= LCD_WIDTH || y >= LCD_HEIGHT) return;
    if (xe >= LCD_WIDTH)  xe = LCD_WIDTH  - 1u;
    if (ye >= LCD_HEIGHT) ye = LCD_HEIGHT - 1u;

    /* 用单色填满一行缓冲（最多 128 像素） */
    uint8_t hi = (uint8_t)(color >> 8);
    uint8_t lo = (uint8_t)(color & 0xFF);
    for (uint16_t i = 0u; i < LCD_WIDTH; i++) {
        s_line[i * 2u]     = hi;
        s_line[i * 2u + 1] = lo;
    }

    uint16_t rw = (uint16_t)(xe - x + 1u);
    uint16_t rh = (uint16_t)(ye - y + 1u);

    LCD_CS_LOW();
    LCD_SetWindow(x, y, xe, ye);
    for (uint16_t r = 0u; r < rh; r++) {
        lcd_spi_burst(s_line, (uint32_t)rw * 2u);
    }
    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

void LCD_DrawString(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg)
{
    uint16_t len = 0u;
    while (str[len] != '\0') len++;
    if (len == 0u) return;

    uint16_t w  = len * FONT_W;
    if (x >= LCD_WIDTH || y >= LCD_HEIGHT) return;
    if (x + w > LCD_WIDTH)  w = LCD_WIDTH  - x;   /* 钳制宽度，避免突发越界 */
    uint16_t xe = x + w - 1u;
    uint16_t ye = y + FONT_H - 1u;
    if (ye >= LCD_HEIGHT) ye = LCD_HEIGHT - 1u;

    uint8_t hi_f = (uint8_t)(fg >> 8);
    uint8_t lo_f = (uint8_t)(fg & 0xFF);
    uint8_t hi_b = (uint8_t)(bg >> 8);
    uint8_t lo_b = (uint8_t)(bg & 0xFF);

    LCD_CS_LOW();
    LCD_SetWindow(x, y, xe, ye);
    for (uint8_t row = 0u; row < FONT_H; row++) {
        uint16_t p = 0u;
        const char *s = str;
        while (*s != '\0') {
            const uint8_t *g = Font8x16_GetGlyph(*s++);
            for (uint8_t b = 0u; b < FONT_W; b++) {
                if ((g[row] >> (7u - b)) & 0x01u) {
                    s_line[p]     = hi_f; s_line[p + 1u] = lo_f;
                } else {
                    s_line[p]     = hi_b; s_line[p + 1u] = lo_b;
                }
                p += 2u;
            }
        }
        lcd_spi_burst(s_line, (uint32_t)w * 2u);
    }
    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

/* ==========================================================================
 * 路线 B：RLE 压缩（[cnt_hi, cnt_lo, pix_hi, pix_lo] * N）
 *         适合 logo / UI / 大片纯色；照片类压缩率差，不建议
 * ========================================================================== */

void LCD_ShowImageRLE565(const uint8_t *rle)
{
    const uint16_t total = LCD_WIDTH * LCD_HEIGHT;
    uint16_t x = 0;
    uint16_t produced = 0;

    LCD_CS_LOW();
    LCD_SetWindow(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1);

    while (produced < total) {
        uint16_t cnt = ((uint16_t)rle[0] << 8) | rle[1];
        uint8_t  hi  = rle[2];
        uint8_t  lo  = rle[3];
        rle += 4;

        while (cnt--) {
            s_line[x * 2]     = hi;
            s_line[x * 2 + 1] = lo;
            x++;
            produced++;
            if (x == LCD_WIDTH) {                  /* 攒满一行就发 */
                lcd_spi_burst(s_line, sizeof(s_line));
                x = 0;
            }
            if (produced >= total) { break; }      /* 防止数据越界 */
        }
    }

    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

/* ==========================================================================
 * 路线 C：调色板（索引存 Flash，逐行展开成 RGB565）
 * ========================================================================== */

void LCD_ShowImagePal8(const uint8_t *idx, const uint16_t *pal)
{
    uint32_t p = 0;
    uint16_t y, x;

    LCD_CS_LOW();
    LCD_SetWindow(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1);

    for (y = 0; y < LCD_HEIGHT; y++) {
        for (x = 0; x < LCD_WIDTH; x++) {
            uint16_t c = pal[idx[p++]];
            s_line[x * 2]     = (uint8_t)(c >> 8);
            s_line[x * 2 + 1] = (uint8_t)(c & 0xFF);
        }
        lcd_spi_burst(s_line, sizeof(s_line));
    }

    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

void LCD_ShowImagePal4(const uint8_t *idx, const uint16_t *pal)
{
    uint32_t p = 0;
    uint16_t y, x;

    LCD_CS_LOW();
    LCD_SetWindow(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1);

    for (y = 0; y < LCD_HEIGHT; y++) {
        for (x = 0; x < LCD_WIDTH; x += 2) {
            uint8_t b = idx[p++];
            uint16_t c0 = pal[(b >> 4) & 0x0F];
            uint16_t c1 = pal[b & 0x0F];
            s_line[x * 2]         = (uint8_t)(c0 >> 8);
            s_line[x * 2 + 1]     = (uint8_t)(c0 & 0xFF);
            s_line[x * 2 + 2]     = (uint8_t)(c1 >> 8);
            s_line[x * 2 + 3]     = (uint8_t)(c1 & 0xFF);
        }
        lcd_spi_burst(s_line, sizeof(s_line));
    }

    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

/* ==========================================================================
 * 1px 点 / 线 / 框 / 点串（投影笔画用）
 * ==========================================================================
 * 面板没有帧缓冲可读改写，所以"画一个点"= 设 1x1 窗口 + 写 2 字节颜色，
 * 单点约 13 字节 SPI（12MHz 下约 9us）。
 */

void LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color)
{
    if (x >= LCD_WIDTH || y >= LCD_HEIGHT) { return; }
    LCD_CS_LOW();
    LCD_SetWindow(x, y, x, y);
    LCD_WriteData16(color);
    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

void LCD_DrawHLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color)
{
    LCD_FillRect(x, y, w, 1u, color);
}

void LCD_DrawVLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color)
{
    LCD_FillRect(x, y, 1u, h, color);
}

void LCD_DrawRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if (w == 0u || h == 0u) { return; }
    LCD_DrawHLine(x, y, w, color);
    LCD_DrawHLine(x, (uint16_t)(y + h - 1u), w, color);
    LCD_DrawVLine(x, y, h, color);
    LCD_DrawVLine((uint16_t)(x + w - 1u), y, h, color);
}

/**
 * 点表里相邻点保证 8 邻接（最多差 1px），顺序画出来就是 1px 宽的线。
 * 整段只在首尾动 CS：中间每隔一个点都要发 0x2A/0x2B/0x2C，
 * 但 CS 始终为低 —— 绝不能抬 CS 中断一次笔画（GC9106 会丢 GRAM 写入）。
 */
void LCD_DrawPointsRun(const uint8_t *xy, uint16_t count, uint16_t color)
{
    if (count == 0u) { return; }

    LCD_CS_LOW();
    while (count-- > 0u) {
        uint16_t px = xy[0];
        uint16_t py = xy[1];
        xy += 2;

#if (LCD_DRAW_MIRROR_X)
        px = (uint16_t)(LCD_WIDTH - 1u - px);
#endif
        if (px >= LCD_WIDTH || py >= LCD_HEIGHT) { continue; }

#if (LCD_POINT_SIZE == 2)
        {
            uint16_t xe = (uint16_t)(px + 1u);
            uint16_t ye = (uint16_t)(py + 1u);
            uint8_t  i;
            if (xe >= LCD_WIDTH)  { xe = px; }
            if (ye >= LCD_HEIGHT) { ye = py; }
            LCD_SetWindow(px, py, xe, ye);
            for (i = 0u; i < 4u; i++) { LCD_WriteData16(color); }
        }
#else
        LCD_SetWindow(px, py, px, py);
        LCD_WriteData16(color);
#endif
    }
    lcd_spi_wait_idle();
    LCD_CS_HIGH();
}

/* ==========================================================================
 * 延时
 * ========================================================================== */

void LCD_DelayMs(uint32_t ms)
{
    SysTickDelay(ms);
}
