#ifndef HARP_CH32H417_H
#define HARP_CH32H417_H
// CH32H417 support functions for the Harp Core (timebase, unique ID,
// bootloader entry, and peripheral clock helpers).
#include <stdint.h>
#include <stdbool.h>
#include <ch32h417.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * \brief interrupt handler attribute.
 * \details WCH's GCC fork (MounRiver) supports the "WCH-Interrupt-fast"
 *  attribute, which relies on the QingKe hardware prologue/epilogue (HPE).
 *  Generic RISC-V GCC builds use the standard interrupt attribute, which is
 *  also correct (but slower) with HPE enabled.
 */
#ifndef HARP_CH32_INTERRUPT
#if defined(HARP_CH32_WCH_INTERRUPT_FAST)
#define HARP_CH32_INTERRUPT __attribute__((interrupt("WCH-Interrupt-fast")))
#else
#define HARP_CH32_INTERRUPT __attribute__((interrupt))
#endif
#endif

/**
 * \brief Timer used as the free-running 64-bit microsecond timebase.
 * \note TIM9 (32-bit) is reserved by the Harp Core. TIM12 is reserved by the
 *  USB driver for the USB3 -> USB2 fallback timeout.
 */
#define HARP_CH32_TIMEBASE_TIM          TIM9
#define HARP_CH32_TIMEBASE_TIM_IRQn     TIM9_IRQn
#define HARP_CH32_TIMEBASE_TIM_RCC      RCC_HB2Periph_TIM9
#define HARP_CH32_USB_TIMER_TIM         TIM12
#define HARP_CH32_USB_TIMER_TIM_IRQn    TIM12_IRQn
#define HARP_CH32_USB_TIMER_TIM_RCC     RCC_HB2Periph_TIM12

/**
 * \brief Input clock frequency (in Hz) of TIM9-TIM12. Defaults to HCLK,
 *  matching WCH's examples. Define HARP_CH32_TIMER_CLK_HZ to override it.
 */
uint32_t harp_ch32_timer_clk_hz(void);

/**
 * \brief Start the 64-bit microsecond timebase. Safe to call repeatedly.
 * \note Must be called after SystemInit() / SystemAndCoreClockUpdate().
 *  The Harp Core and HarpSynchronizer call this automatically.
 */
void harp_ch32_timebase_init(void);

/**
 * \brief Monotonic 64-bit system time in microseconds since
 *  harp_ch32_timebase_init(). Same name/semantics as the pico-sdk function.
 */
uint64_t time_us_64(void);

/// Lower 32 bits of time_us_64().
uint32_t time_us_32(void);

/// Busy-wait for at least \p us microseconds.
void harp_ch32_delay_us(uint32_t us);

/// Copy the 8-byte factory unique ID into \p id.
void harp_ch32_get_unique_id(uint8_t id[8]);

/// Reboot into the factory (USB/USART ISP) bootloader. Does not return.
void harp_ch32_reset_to_bootloader(void);

/// Enable the clock of the specified GPIO port.
void harp_ch32_gpio_clock_enable(GPIO_TypeDef* port);

/// Enable the clock of the specified USART and return its IRQ number.
IRQn_Type harp_ch32_usart_clock_enable(USART_TypeDef* usart);

#ifdef __cplusplus
}
#endif

#endif // HARP_CH32H417_H
