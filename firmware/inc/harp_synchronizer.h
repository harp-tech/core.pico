#ifndef HARP_SYNCHRONIZER_H
#define HARP_SYNCHRONIZER_H
#include <stdint.h>
#include <stddef.h>
#if defined(HARP_PLATFORM_CH32H417)
#include <harp_ch32h417.h>
#else
#include <pico/stdlib.h>
#include <hardware/uart.h>
#include <hardware/irq.h>
#include <hardware/sync.h>
#include <hardware/structs/timer.h>
#endif

#ifdef DEBUG
#include <cstdio> // for printf
#endif

inline constexpr uint32_t HARP_SYNC_BAUDRATE = 100'000;
inline constexpr size_t HARP_SYNC_DATA_BITS = 8;
inline constexpr size_t HARP_SYNC_STOP_BITS = 1;
#if defined(HARP_PLATFORM_CH32H417)
#define HARP_SYNC_PARITY (USART_Parity_No)
#else
#define HARP_SYNC_PARITY (UART_PARITY_NONE)
#endif

// time (in [us]) from the **end** of the last packet byte and the time
// specified in that packet.
inline constexpr int32_t HARP_SYNC_OFFSET_US = (672 - 90);

/// Synchronizer that updates Harp time per specific uart input. Singleton.
class HarpSynchronizer
{
public:
    enum SyncState
    {
        RECEIVE_HEADER_0,
        RECEIVE_HEADER_1,
        RECEIVE_TIMESTAMP
    };

private:
    // Make constructor/destructor private.
#if defined(HARP_PLATFORM_CH32H417)
    HarpSynchronizer(USART_TypeDef* usart, GPIO_TypeDef* rx_port,
                     uint16_t rx_pin, uint8_t rx_af);
#else
    HarpSynchronizer(uart_inst_t* uart_id, uint8_t uart_rx_pin);
#endif
    ~HarpSynchronizer();
public:
    // Disable default constructor, copy constructor, and assignment operator.
    HarpSynchronizer() = delete;
    HarpSynchronizer(HarpSynchronizer& other) = delete;
    void operator=(const HarpSynchronizer& other) = delete;

#if defined(HARP_PLATFORM_CH32H417)
/**
 * \brief init the HarpSynchronizer singleton and return a reference to it.
 * \param usart the USART peripheral (USART1 - USART8) receiving the sync
 *  signal.
 * \param rx_port the GPIO port of the USART RX pin (i.e: GPIOB).
 * \param rx_pin the GPIO pin mask of the USART RX pin (i.e: GPIO_Pin_11).
 * \param rx_af the alternate function connecting the pin to the USART RX
 *  signal (i.e: GPIO_AF7).
 * \note the matching USARTx_IRQHandler must forward to
 *  usart_irq_handler(). Use HARP_SYNC_USART_IRQ_HANDLER() to define it.
 */
    static HarpSynchronizer& init(USART_TypeDef* usart, GPIO_TypeDef* rx_port,
                                  uint16_t rx_pin, uint8_t rx_af);

/**
 * \brief USART RX interrupt handler. Must be called from the
 *  USARTx_IRQHandler of the USART passed to init().
 */
    static void usart_irq_handler() {uart_rx_callback();}
#else
/**
 * \brief init the HarpSynchronizer singleton and return a reference to it.
 */
    static HarpSynchronizer& init(uart_inst_t* uart, uint8_t uart_rx_pin);
#endif

/**
 * \brief return a pointer to the one-and-only instance or nullptr if
 *      init() was never called.
 */
    static HarpSynchronizer& instance(){return *self;}

/**
 * \brief convert system time (in 64-bit microseconds) to local system time
 *  (in 64-bit microseconds)
 * \details this utility function is useful for timestamping events in the
 *  local time domain and then calculating when they happened in Harp time.
 * \note if the device is unsynchronized (i.e: offset = 0), the returned time
 *  will be in local system time.
 */
    static inline uint64_t system_to_harp_us_64(uint64_t system_time_us)
    {return system_time_us - self->offset_us_64_;}

/**
 * \brief Override the current Harp time with a specific time.
 * \note useful if a separate entity besides the synchronizer input jack
 *  needs to set the time (i.e: specifying the time over Harp protocol by
 *  writing to timestamp registers).
 */
    static inline void set_harp_time_us_64(uint64_t harp_time_us)
    {self->offset_us_64_ = ::time_us_64() - harp_time_us;}

/**
 * \brief get the total elapsed microseconds (64-bit) in "Harp" time.
 * \warning this value is not monotonic and can change at any time if an
 *  external synchronizer is physically connected and operating.
 * \note if the device is unsynchronized (i.e: offset = 0), the returned time
 *  will be in local system time.
 */
    static inline uint64_t time_us_64()
    {return system_to_harp_us_64(::time_us_64());}

/**
 * \brief get the total elapsed microseconds (32-bit) in "Harp" time.
 * \warning this value is not monotonic and can change at any time if an
 *  external synchronizer is physically connected and operating.
 */
    static inline uint32_t time_us_32()
    {return uint32_t(time_us_64());}    // FIXME: this should execute faster
                                        // but truncating for speed involves
                                        // checking a bunch of edge cases.

/**
 * \brief convert harp time (in 64-bit microseconds) to local system time
 *  (in 64-bit microseconds).
 * \details this utility function is useful for setting alarms in the device's
 *  local time domain, which is monotonic and unchanged by adjustments to
 *  the harp time.
 */
    static inline uint64_t harp_to_system_us_64(uint64_t harp_time_us)
    {return harp_time_us + self->offset_us_64_;}

/**
 * \brief convert harp time (in 32-bit microseconds) to local system time
 *  (in 32-bit microseconds).
 * \details this utility function is useful for setting alarms in the device's
 *  local time domain, which is monotonic and unchanged by adjustments to
 *  the harp time.
 */
    static inline uint32_t harp_to_system_us_32(uint64_t harp_time_us)
    {return uint32_t(harp_to_system_us_64(harp_time_us));}

/**
 * \brief true if the synchronizer has received at least one external sync
 *  signal.
 */
    static inline bool is_synced()
    {return self->has_synced_;}

private:
/**
 * \brief a pointer to the one-and-only instance or nullptr if init() was
 *      never called.
 */
    static inline HarpSynchronizer* self = nullptr;

/**
 * \brief Callback fn for uart interrupt triggered when a new byte arrives.
 * \note Interrupt callbacks must be static, so this fn refers use the self ptr
 *      to access the singleton data members.
 */
    static void uart_rx_callback();

#if defined(HARP_PLATFORM_CH32H417)
    static inline bool uart_rx_readable()
    {return self->uart_id_->STATR & (USART_FLAG_RXNE | USART_FLAG_ORE);}
    static inline uint8_t uart_rx_getc()
    {return uint8_t(self->uart_id_->DATAR);}

    USART_TypeDef* uart_id_;
#else
    static inline bool uart_rx_readable()
    {return uart_is_readable(self->uart_id_);}
    static inline uint8_t uart_rx_getc()
    {return uint8_t(uart_getc(self->uart_id_));}

    uart_inst_t* uart_id_;
#endif

    // members edited within an ISR must be volatile.
    volatile SyncState state_;
    volatile uint8_t packet_index_;
    volatile bool new_timestamp_;

    volatile uint64_t offset_us_64_;

    volatile bool has_synced_;
/**
 * \brief container to store the little-endian timestamp and then
 *  reinterpret-cast to the value.
 */
    alignas(uint32_t) volatile uint8_t sync_data_[4];

/**
 * \brief HarpCore is a friend such that updating the HarpCore's timestamp
 *  registers will update the HarpSynchronizer #offset_us_64_ instead of
 *  the HarpCore's internal offset.
 */
    friend class HarpCore;
};

#if defined(HARP_PLATFORM_CH32H417)
/**
 * \brief Define the USART interrupt handler that feeds the HarpSynchronizer.
 * \details Place once in application code, naming the handler of the USART
 *  passed to HarpSynchronizer::init(), i.e:
 *  `HARP_SYNC_USART_IRQ_HANDLER(USART3_IRQHandler)`
 */
#define HARP_SYNC_USART_IRQ_HANDLER(handler_name) \
    extern "C" HARP_CH32_INTERRUPT void handler_name(void); \
    extern "C" void handler_name(void) \
    {HarpSynchronizer::usart_irq_handler();}
#endif

#endif // HARP_SYNCHRONIZER_H
