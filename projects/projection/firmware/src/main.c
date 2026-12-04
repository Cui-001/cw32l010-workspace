/**
 * @file    main.c
 * @brief   CW32L010 + 1.77"(128x160) —— 屏中心 12x12mm 区域内的 1px 笔画字母演示
 *
 * 目标：投影用的"毫米级显示区"。只在屏中心一块 12.0mm 见方（54px）里写字，
 *       线条严格 1 像素宽，按笔顺逐点显示 —— 看起来就是有人在写。
 *
 * 行为（自动循环）：
 *   1. 从第一笔第一个点开始，以恒定速度把字母"写"出来（约 300 像素/秒）；
 *   2. 写完停留 HOLD_MS；
 *   3. 自上而下擦掉（一条擦除动画，不是整块闪没）；
 *   4. 空 GAP_MS 后自动换下一个字母：A B C G P W Y -> A ...
 *
 * 按键（屏下方那颗小板上）：
 *   PB05 = 下一个字母      PB04 = 上一个字母
 *   任何时候按下都立刻切页（并重新从第一笔开始写）。
 *
 * 笔画数据：firmware/bsp/letter_path.c（tools/make_letter_path.py 生成）
 *   12mm -> 54px，7 个字母共 1031 点（每点 2 字节，约 2.0KB Flash）。
 */
#include "cw32l010.h"
#include "cw32l010_gpio.h"
#include "cw32l010_sysctrl.h"
#include "cw32l010_systick.h"
#include "lcd_panel.h"
#include "letter_path.h"

/* HSI 48MHz；InitTick 用它算 SysTick 重载值，写错则所有延时不准 */
#define HCLK_FREQ               48000000UL

/* ==========================================================================
 * 可调参数
 * ========================================================================== */

/* 主题：
 *   0 = 白底黑字（反射式观察：投影到纸上 / 直接用眼睛看屏）
 *   1 = 黑底白字（透射式投影：只有笔画发光，背景不漏光，对比度高得多）
 * 光路如果是"屏 -> 镜片 -> 墙"，建议先用 1。 */
#define USE_DARK_THEME          0

#if USE_DARK_THEME
  #define PAPER_COLOR           RGB565(0, 0, 0)
  #define INK_COLOR             RGB565(255, 255, 255)
#else
  #define PAPER_COLOR           RGB565(255, 255, 255)
  #define INK_COLOR             RGB565(0, 0, 0)
#endif

/* 书写速度：PTS_PER_TICK 个点 / TICK_MS 毫秒。
 * 点表是 8 邻接的，所以"点/秒"≈"像素/秒"。
 * 5 点 / 16ms ≈ 310 px/s，一个字母（100~200 点）写 0.4~0.7 秒。 */
#define TICK_MS                 16u
#define PTS_PER_TICK            5u

#define HOLD_MS                 2200u   /* 写完停留 */
#define GAP_MS                  260u    /* 擦完到下一笔之间的空白 */
#define ERASE_STEP_ROWS         9u      /* 每次擦 9 行：56 行 / 9 ≈ 7 拍 ≈ 60ms */
#define ERASE_TICK_MS           8u

/* 调试开关 */
#define SHOW_BOOT_INFO          0       /* 1 = 开机在顶部打一行字（面板/分辨率自检） */
#define SHOW_BOX_MARK           0       /* 1 = 把 12mm 目标框画成 1px 细线（用卡尺量尺寸时开） */

/* ==========================================================================
 * 休眠 / 唤醒
 * ==========================================================================
 * 30 秒没按任何键 -> 关背光 + MCU 深睡；按下任一键立即唤醒并继续演示。
 */
#define IDLE_SLEEP_MS           30000u  /* 多久没按键就睡（调试试 5000 更快看到效果） */

/* 面板要不要一起睡（0x10 Sleep In）
 *   0 = 只关背光，面板 GRAM 保留 —— 唤醒几毫秒就恢复原画面，投影上不闪白。默认。
 *   1 = 面板也睡，再省 20~50µA；但这块 GC9106 用 0x11 叫不回来（2026-12-02 实测），
 *       唤醒必须硬复位 + 重跑完整 LCD_Init（约 600ms，投影会看到一次闪屏）。
 *       ★ 省的那点电流不值这个风险，除非你实测确认这套屏 SleepOut 可用。 */
#define SLEEP_PANEL             0

/* ==========================================================================
 * 参数校验回调：库只声明不实现，应用层必须给，否则链接报 L6218E
 * ========================================================================== */
void assert_failed(uint8_t *file, uint32_t line)
{
    volatile uint32_t d;
    (void)file;
    (void)line;
    while (1) {
        PB02_SETHIGH();
        for (d = 0; d < 300000u; d++) { }
        PB02_SETLOW();
        for (d = 0; d < 300000u; d++) { }
    }
}

/* ==========================================================================
 * 状态机
 * ========================================================================== */
typedef enum {
    ST_WRITE = 0,       /* 正在逐点写 */
    ST_HOLD,            /* 写完了，停着给人看 */
    ST_ERASE,           /* 自上而下擦 */
    ST_GAP              /* 擦完的空档 */
} anim_st_t;

static uint8_t   s_page;        /* 当前字母页号 */
static anim_st_t s_st;
static uint16_t  s_shown;       /* 已画出的点数 */
static uint16_t  s_erase_y;     /* 擦除进度（相对框顶的行号） */
static uint32_t  s_due;         /* 下一拍的时刻 */
static uint32_t  s_active;      /* 最后一次按键的时刻（超时就睡） */

/* 擦除区（比框大 1px，免得笔画贴边留残影） */
static uint16_t area_x(void) { return (uint16_t)(g_box_x0 ? (g_box_x0 - 1u) : 0u); }
static uint16_t area_y(void) { return (uint16_t)(g_box_y0 - 1u); }
static uint16_t area_w(void) { return (uint16_t)(g_box_size + 2u); }
static uint16_t area_h(void) { return (uint16_t)(g_box_size + 2u); }

static uint16_t page_begin(uint8_t p) { return g_letter_off[p]; }

static uint16_t page_total(uint8_t p)
{
    return (uint16_t)(g_letter_off[(uint16_t)(p + 1u)] - g_letter_off[p]);
}

static void draw_points(uint8_t p, uint16_t from, uint16_t to)
{
    uint16_t base;
    if (to <= from) { return; }
    base = (uint16_t)(page_begin(p) + from);
    LCD_DrawPointsRun(&g_pts_xy[(uint16_t)(base * 2u)], (uint16_t)(to - from), INK_COLOR);
}

static void clear_area(void)
{
    LCD_FillRect(area_x(), area_y(), area_w(), area_h(), PAPER_COLOR);
}

/* 起一页：清干净，从第一笔第一个点开始 */
static void start_page(uint8_t p, uint32_t now)
{
    s_page  = p;
    s_shown = 0u;
    s_st    = ST_WRITE;
    s_due   = now;
    clear_area();
}

/* ==========================================================================
 * 按键（按下接地、内部上拉；25ms 消抖，只报一次）
 * ========================================================================== */
static uint8_t  s_key_raw;
static uint8_t  s_key_done;     /* 这一次按下已经报过了 */
static uint32_t s_key_time;

static int8_t key_event(uint32_t now)
{
    uint8_t raw = 0u;

    if (KEY_NEXT_PRESSED())      { raw = 1u; }
    else if (KEY_PREV_PRESSED()) { raw = 2u; }

    if (raw != s_key_raw) {          /* 电平变了：重新计时 */
        s_key_raw  = raw;
        s_key_time = now;
        s_key_done = 0u;
        return 0;
    }
    if (raw == 0u) { return 0; }     /* 松开了，等下一次按下 */
    if (s_key_done != 0u) { return 0; }

    if ((uint32_t)(now - s_key_time) >= 25u) {   /* 稳定 25ms = 真按下 */
        s_key_done = 1u;
        return (raw == 1u) ? (int8_t)1 : (int8_t)-1;
    }
    return 0;
}

static void key_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    SYSCTRL_AHBPeriphClk_Enable(SYSCTRL_AHB_PERIPH_GPIOB, ENABLE);

    /* ★ 必须是上拉输入：按键另一端接地，配下拉会恒低（永远"按着"） */
    gpio.Pins = KEY_PIN_MASK;
    gpio.Mode = GPIO_MODE_INPUT_PULLUP;
    gpio.IT   = GPIO_IT_NONE;
    GPIO_Init(KEY_PORT, &gpio);
}

/* ==========================================================================
 * 休眠 / 唤醒
 * ========================================================================== */

/** 低功耗 GPIO：睡到按键为止，期间只要"不耗电、不误触"两件事 */
static void gpio_low_power(void)
{
    GPIO_InitTypeDef lp = {0};
    const uint32_t pa_mask = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3 |
                             GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6;

    lp.IT = GPIO_IT_NONE;

    /* ---- 先把"绝不能变的"钉死：CS 高（不选中）、RST 高（不复位）、DC 高 ----
     * ★ RST 拉低 = 硬复位面板，清掉寄存器和显存；这条屏没有硬件断电，
     *   一旦复位，唤醒只开背光就是白屏。所以 RST 必须留高（高电平不耗电）。
     * ★ CS 拉低会让唤醒初期 SCK/MOSI 重配时的电平抖动被面板当前钟收进去。 */
    lp.Mode = GPIO_MODE_OUTPUT_PP;
    lp.Pins = GPIO_PIN_1;  GPIO_Init(CW_GPIOB, &lp); PB01_AFx_GPIO(); CW_GPIOB->BSRR = GPIO_PIN_1;
    lp.Pins = GPIO_PIN_6;  GPIO_Init(CW_GPIOB, &lp); PB06_AFx_GPIO(); CW_GPIOB->BSRR = GPIO_PIN_6;
    lp.Pins = GPIO_PIN_0;  GPIO_Init(CW_GPIOB, &lp); PB00_AFx_GPIO(); CW_GPIOB->BSRR = GPIO_PIN_0;

    /* 背光灭（唯一真正"看得见"的休眠动作） */
    lp.Pins = GPIO_PIN_2;  GPIO_Init(CW_GPIOB, &lp); PB02_AFx_GPIO(); CW_GPIOB->BRR  = GPIO_PIN_2;

    /* PB03 = 外挂 Flash CS#，板上有 10k 上拉 —— 浮空输入即可（不选中，最省） */
    lp.Mode = GPIO_MODE_INPUT;
    lp.Pins = GPIO_PIN_3;  GPIO_Init(CW_GPIOB, &lp); PB03_AFx_GPIO();

    /* ---- PA00~PA06：推挽输出低（SCK/MOSI 也拉低；此时面板 CS 已高，不会收） ----
     * ★ GPIO_Init 不复位 AF：SPI 占过的 PA04/PA05 必须显式切回 GPIO，
     *   否则脚还挂在 SPI 上，"输出低"根本没生效。 */
    lp.Mode = GPIO_MODE_OUTPUT_PP;
    lp.Pins = pa_mask;
    GPIO_Init(CW_GPIOA, &lp);
    PA00_AFx_GPIO(); PA01_AFx_GPIO(); PA02_AFx_GPIO(); PA03_AFx_GPIO();
    PA04_AFx_GPIO(); PA05_AFx_GPIO(); PA06_AFx_GPIO();
    CW_GPIOA->BRR = pa_mask;

    /* ---- 两个按键：内部上拉输入，按下=拉低 产生下降沿（唤醒源） ----
     * ★ 必须是上拉：按键另一端接地，配下拉会恒低 —— 既睡不着也没有唤醒沿。 */
    lp.Mode = GPIO_MODE_INPUT_PULLUP;
    lp.Pins = KEY_PIN_MASK;
    GPIO_Init(CW_GPIOB, &lp);
    PB04_AFx_GPIO(); PB05_AFx_GPIO();
}

/** 睡到有按键按下为止；返回前已把时钟/SPI/显示全部恢复，可以直接接着画 */
static void enter_sleep(void)
{
    LCD_Backlight(0);                       /* 先黑屏，后面才动 GPIO */
#if SLEEP_PANEL
    LCD_SleepIn();
#endif
    SPI_Cmd(CW_SPI, DISABLE);               /* SPI 深睡期间不用，关掉少漏一点 */

    gpio_low_power();

    /* SysTick 必须关：它每 1ms 会把 MCU 从深睡拖出来，等于没睡 */
    SysTick->CTRL &= ~(SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk);

    /* 武装唤醒源：两个按键的下降沿（同一中断向量） */
    CW_GPIOB->FALLIE |= KEY_PIN_MASK;
    NVIC_EnableIRQ(GPIOB_IRQn);

    /* ★★ 每次 WFI 前都要清掉所有挂起标志：只要有一个中断还 pending，
     *    WFI 会立刻返回，这个 do/while 就变成满速空转 —— 背光已关、看着像睡了，
     *    实际 MCU 全速跑（实测 40mA）。 */
    do {
        GPIOB_INTFLAG_CLR(KEY_PIN_MASK);
        NVIC_ClearPendingIRQ(GPIOB_IRQn);
        SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
        SYSCTRL_GotoDeepSleep();
    } while (!KEY_PRESSED());

    /* ---- 被按键叫醒 ---- */
    NVIC_DisableIRQ(GPIOB_IRQn);
    CW_GPIOB->FALLIE &= ~KEY_PIN_MASK;
    GPIOB_INTFLAG_CLR(KEY_PIN_MASK);

    /* 恢复时钟与 1ms 节拍（LCD_DelayMs / GetTick 都依赖它） */
    SYSCTRL_HSI_Enable(SYSCTRL_HSIOSC_DIV1);
    SystemCoreClockUpdate();
    InitTick(HCLK_FREQ);

    /* 等手松开（最多 3s）：这次"唤醒按"不该再被当成翻页 */
    {
        uint32_t t0 = GetTick();
        while (KEY_PRESSED() && (uint32_t)(GetTick() - t0) < 3000u) { }
    }

    /* 深睡会丢 SPI 模块状态，LCD_HwInit 里自带 SPI1_DeInit + 复用重配 */
    LCD_HwInit();
    key_init();                             /* 按键脚也重配一遍（上拉输入），别赌 GPIO 配置没丢 */

#if SLEEP_PANEL
    /* 面板真睡过(0x10) 只能硬复位重来，并且 GRAM 是随机值，要重铺底色 */
    LCD_Init();
    LCD_FillColor(PAPER_COLOR);
#endif

    LCD_Backlight(1);                       /* 背光最后开，避免看到复位/刷屏过程 */
}

/* 按键唤醒中断：只清标志，收尾工作交给 enter_sleep 的 WFI 返回处 */
void GPIOB_IRQHandler(void)
{
    GPIOB_INTFLAG_CLR(KEY_PIN_MASK);
}

/* ==========================================================================
 * 主函数
 * ========================================================================== */
int32_t main(void)
{
    uint32_t now;
    int8_t   k;

    SYSCTRL_HSI_Enable(SYSCTRL_HSIOSC_DIV1);
    SystemCoreClockUpdate();
    InitTick(HCLK_FREQ);            /* ★ 必须在任何 LCD_DelayMs 之前 */

    LCD_HwInit();
    LCD_Init();
    LCD_Backlight(1);
    key_init();

    LCD_FillColor(PAPER_COLOR);     /* 全屏铺底色 */

#if SHOW_BOOT_INFO
    LCD_DrawString(2u, 2u, "12.0MM 54PX", INK_COLOR, PAPER_COLOR);
#endif
#if SHOW_BOX_MARK
    LCD_DrawRect(g_box_x0, g_box_y0, g_box_size, g_box_size, INK_COLOR);
#endif

    s_active = GetTick();
    start_page(0u, s_active);

    while (1) {
        now = GetTick();

        /* ---- 按键：立即切页 ---- */
        k = key_event(now);
        if (k > 0) {
            s_active = now;
            start_page((uint8_t)((s_page + 1u) % LETTER_COUNT), now);
            continue;
        }
        if (k < 0) {
            s_active = now;
            start_page((uint8_t)((s_page + (uint8_t)(LETTER_COUNT - 1u)) % LETTER_COUNT), now);
            continue;
        }

        /* ---- 30s 没按键 -> 深睡，按键唤醒后从当前字母重新写 ---- */
        if ((uint32_t)(now - s_active) >= IDLE_SLEEP_MS) {
            enter_sleep();
            now        = GetTick();
            s_active   = now;
            s_key_raw  = 0u;        /* 睡醒后按键状态重新学一遍 */
            s_key_done = 0u;
            s_key_time = now;
            start_page(s_page, now);
            continue;
        }

        /* ---- 动画状态机 ---- */
        if ((int32_t)(now - s_due) < 0) { continue; }

        switch (s_st) {
        case ST_WRITE: {
            uint16_t total = page_total(s_page);
            uint16_t n     = (uint16_t)(total - s_shown);

            if (n > PTS_PER_TICK) { n = PTS_PER_TICK; }
            draw_points(s_page, s_shown, (uint16_t)(s_shown + n));
            s_shown = (uint16_t)(s_shown + n);

            if (s_shown >= total) {             /* 写完了 */
                s_st  = ST_HOLD;
                s_due = now + HOLD_MS;
            } else {
                s_due = now + TICK_MS;
            }
            break;
        }

        case ST_HOLD:                           /* 停留结束 -> 开始擦 */
            s_erase_y = 0u;
            s_st      = ST_ERASE;
            s_due     = now;
            break;

        case ST_ERASE: {
            uint16_t y = (uint16_t)(area_y() + s_erase_y);
            uint16_t h = (uint16_t)(area_h() - s_erase_y);

            if (h > ERASE_STEP_ROWS) { h = ERASE_STEP_ROWS; }
            LCD_FillRect(area_x(), y, area_w(), h, PAPER_COLOR);

            s_erase_y = (uint16_t)(s_erase_y + h);
            if (s_erase_y >= area_h()) {        /* 擦到框底了 */
                s_st  = ST_GAP;
                s_due = now + GAP_MS;
            } else {
                s_due = now + ERASE_TICK_MS;
            }
            break;
        }

        case ST_GAP:                            /* 空档结束 -> 下一个字母 */
        default:
            start_page((uint8_t)((s_page + 1u) % LETTER_COUNT), now);
            break;
        }
    }
}
