#include <harp_ch32h417.h>

#ifndef HARP_CH32_UNIQUE_ID_ADDR
// Factory-programmed 64-bit unique ID (electronic signature) region.
#define HARP_CH32_UNIQUE_ID_ADDR (0x1FFFF7E8u)
#endif

static volatile uint32_t s_timebase_hi = 0;
static volatile bool s_timebase_started = false;

uint32_t harp_ch32_timer_clk_hz(void)
{
#if defined(HARP_CH32_TIMER_CLK_HZ)
    return HARP_CH32_TIMER_CLK_HZ;
#else
    RCC_ClocksTypeDef clocks = {0};
    RCC_GetClocksFreq(&clocks);
    return clocks.HCLK_Frequency;
#endif
}

void harp_ch32_timebase_init(void)
{
    if (s_timebase_started)
        return;
    TIM9_12_TimeBaseInitTypeDef tim_init = {0};
    RCC_HB2PeriphClockCmd(HARP_CH32_TIMEBASE_TIM_RCC, ENABLE);
    tim_init.TIM_Period = 0xFFFFFFFF;
    tim_init.TIM_Prescaler = (uint16_t)(harp_ch32_timer_clk_hz() / 1000000u - 1u);
    tim_init.TIM_ClockDivision = TIM_CKD_DIV1;
    tim_init.TIM_CounterMode = TIM_CounterMode_Up;
    TIM9_12_TimeBaseInit(HARP_CH32_TIMEBASE_TIM, &tim_init);
    // TimeBaseInit generates an update event to load the prescaler.
    HARP_CH32_TIMEBASE_TIM->INTFR = (uint16_t)~TIM_IT_Update;
    HARP_CH32_TIMEBASE_TIM->CNT_32 = 0;
    s_timebase_hi = 0;
    HARP_CH32_TIMEBASE_TIM->DMAINTENR |= TIM_IT_Update;
    NVIC_EnableIRQ(HARP_CH32_TIMEBASE_TIM_IRQn);
    HARP_CH32_TIMEBASE_TIM->CTLR1 |= TIM_CEN;
    s_timebase_started = true;
}

void TIM9_IRQHandler(void) HARP_CH32_INTERRUPT;
void TIM9_IRQHandler(void)
{
    if (HARP_CH32_TIMEBASE_TIM->INTFR & TIM_IT_Update)
    {
        HARP_CH32_TIMEBASE_TIM->INTFR = (uint16_t)~TIM_IT_Update;
        s_timebase_hi = s_timebase_hi + 1;
    }
}

uint64_t time_us_64(void)
{
    if (!s_timebase_started)
        harp_ch32_timebase_init();
    uint32_t hi, lo;
    bool pending;
    // Handle overflows that happen during the read (or while the overflow
    // interrupt is masked, i.e: when called from a higher-priority ISR).
    do
    {
        hi = s_timebase_hi;
        lo = HARP_CH32_TIMEBASE_TIM->CNT_32;
        pending = (HARP_CH32_TIMEBASE_TIM->INTFR & TIM_IT_Update) != 0;
    } while (hi != s_timebase_hi);
    if (pending && (lo < 0x80000000u))
        ++hi;
    return ((uint64_t)hi << 32) | lo;
}

uint32_t time_us_32(void)
{
    if (!s_timebase_started)
        harp_ch32_timebase_init();
    return HARP_CH32_TIMEBASE_TIM->CNT_32;
}

void harp_ch32_delay_us(uint32_t us)
{
    uint64_t start = time_us_64();
    while ((time_us_64() - start) < us);
}

void harp_ch32_get_unique_id(uint8_t id[8])
{
    const volatile uint8_t* uid = (const volatile uint8_t*)HARP_CH32_UNIQUE_ID_ADDR;
    for (uint8_t i = 0; i < 8; ++i)
        id[i] = uid[i];
}

void harp_ch32_reset_to_bootloader(void)
{
    __disable_irq();
    SystemReset_StartMode(Start_Mode_BOOT);
    NVIC_SystemReset();
    while (1);
}

void harp_ch32_gpio_clock_enable(GPIO_TypeDef* port)
{
    uint32_t periph = 0;
    if (port == GPIOA) periph = RCC_HB2Periph_GPIOA;
    else if (port == GPIOB) periph = RCC_HB2Periph_GPIOB;
    else if (port == GPIOC) periph = RCC_HB2Periph_GPIOC;
    else if (port == GPIOD) periph = RCC_HB2Periph_GPIOD;
    else if (port == GPIOE) periph = RCC_HB2Periph_GPIOE;
    else if (port == GPIOF) periph = RCC_HB2Periph_GPIOF;
    RCC_HB2PeriphClockCmd(periph | RCC_HB2Periph_AFIO, ENABLE);
}

IRQn_Type harp_ch32_usart_clock_enable(USART_TypeDef* usart)
{
    if (usart == USART1)
    {
        RCC_HB2PeriphClockCmd(RCC_HB2Periph_USART1, ENABLE);
        return USART1_IRQn;
    }
    static const struct {USART_TypeDef* usart; uint32_t periph; IRQn_Type irq;}
    hb1_usarts[] =
    {
        {USART2, RCC_HB1Periph_USART2, USART2_IRQn},
        {USART3, RCC_HB1Periph_USART3, USART3_IRQn},
        {USART4, RCC_HB1Periph_USART4, USART4_IRQn},
        {USART5, RCC_HB1Periph_USART5, USART5_IRQn},
        {USART6, RCC_HB1Periph_USART6, USART6_IRQn},
        {USART7, RCC_HB1Periph_USART7, USART7_IRQn},
        {USART8, RCC_HB1Periph_USART8, USART8_IRQn},
    };
    for (uint32_t i = 0; i < sizeof(hb1_usarts)/sizeof(hb1_usarts[0]); ++i)
    {
        if (hb1_usarts[i].usart == usart)
        {
            RCC_HB1PeriphClockCmd(hb1_usarts[i].periph, ENABLE);
            return hb1_usarts[i].irq;
        }
    }
    return USART1_IRQn; // Unreachable for valid USARTs.
}
