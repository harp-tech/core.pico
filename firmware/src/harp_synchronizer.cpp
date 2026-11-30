#include <harp_synchronizer.h>

#if defined(HARP_PLATFORM_CH32H417)
HarpSynchronizer::HarpSynchronizer(USART_TypeDef* usart, GPIO_TypeDef* rx_port,
                                   uint16_t rx_pin, uint8_t rx_af)
:uart_id_{usart}, packet_index_{0}, sync_data_{0, 0, 0, 0},
 state_{RECEIVE_HEADER_0}, new_timestamp_{false}, offset_us_64_{0},
 has_synced_{false}
{
    // Create a pointer to the first (and one-and-only) instance created.
    if (self == nullptr)
        self = this;
    // The offset is computed against the system timebase.
    harp_ch32_timebase_init();
    // Setup the RX pin.
    harp_ch32_gpio_clock_enable(rx_port);
    for (uint8_t pin_source = 0; pin_source < 16; ++pin_source)
    {
        if (rx_pin & (1u << pin_source))
            GPIO_PinAFConfig(rx_port, pin_source, rx_af);
    }
    GPIO_InitTypeDef gpio_init{};
    gpio_init.GPIO_Pin = rx_pin;
    gpio_init.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(rx_port, &gpio_init);
    // Setup usart (RX only).
    IRQn_Type usart_irq = harp_ch32_usart_clock_enable(usart);
    USART_InitTypeDef usart_init{};
    usart_init.USART_BaudRate = HARP_SYNC_BAUDRATE;
    usart_init.USART_WordLength = USART_WordLength_8b;
    usart_init.USART_StopBits = USART_StopBits_1;
    usart_init.USART_Parity = HARP_SYNC_PARITY;
    usart_init.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart_init.USART_Mode = USART_Mode_Rx;
    USART_Init(usart, &usart_init);
    // Enable RX-based interrupts.
    USART_ITConfig(usart, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(usart_irq);
    USART_Cmd(usart, ENABLE);
}
#else

HarpSynchronizer::HarpSynchronizer(uart_inst_t* uart_id, uint8_t uart_rx_pin)
:uart_id_{uart_id}, packet_index_{0}, sync_data_{0, 0, 0, 0},
 state_{RECEIVE_HEADER_0}, new_timestamp_{false}, offset_us_64_{0},
 has_synced_{false}
{
    // Create a pointer to the first (and one-and-only) instance created.
    if (self == nullptr)
        self = this;
    // Setup uart.
    uart_init(uart_id_, HARP_SYNC_BAUDRATE);
    // Disable hardware flow control.
    uart_set_hw_flow(uart_id_, false, false);
    // Set data format
    uart_set_format(uart_id_, HARP_SYNC_DATA_BITS, HARP_SYNC_STOP_BITS,
                    HARP_SYNC_PARITY);
    // Setup the RX pin by using the function select on the GPIO
    gpio_set_function(uart_rx_pin, GPIO_FUNC_UART);
    // Turn off internal FIFO. (FIFO set to size 1.)
    uart_set_fifo_enabled(uart_id, false);
    // Select correct interrupt handler for the UART we are using.
    int uart_irq = (uart_id == uart0) ? UART0_IRQ : UART1_IRQ;
    // Attach the static callback function.
    irq_set_exclusive_handler(uart_irq, uart_rx_callback);
    irq_set_enabled(uart_irq, true);
    // Enable RX-based interrupts.
    uart_set_irq_enables(uart_id_, true, false);
}
#endif

HarpSynchronizer::~HarpSynchronizer(){self = nullptr;}

#if defined(HARP_PLATFORM_CH32H417)
HarpSynchronizer& HarpSynchronizer::init(USART_TypeDef* usart,
                                         GPIO_TypeDef* rx_port,
                                         uint16_t rx_pin, uint8_t rx_af)
{
    static HarpSynchronizer synchronizer(usart, rx_port, rx_pin, rx_af);
    return synchronizer;
}
#else
HarpSynchronizer& HarpSynchronizer::init(uart_inst_t* uart_id,
                                         uint8_t uart_rx_pin)
{
    static HarpSynchronizer synchronizer(uart_id, uart_rx_pin);
    return synchronizer;
}
#endif

void HarpSynchronizer::uart_rx_callback()
{
    // Hush interrupts, since we make assumptions about how long this fn takes.
    //uint32_t interrupt_status = save_and_disable_interrupts();
    SyncState next_state_{self->state_}; // Init next state at curr state value.
    uint8_t new_byte;
    // This State machine "ticks" every time we receive at least one new byte.
    // Handle next-state/output logic.
    while (uart_rx_readable() and not self->new_timestamp_)
    {
        new_byte = uart_rx_getc();
        #ifdef DEBUG
        //printf("state: %d | byte: 0x%x\r\n", self->state_, new_byte);
        #endif
        switch (self->state_)
        {
            case RECEIVE_HEADER_0:
                if (new_byte == 0xAA)
                    next_state_ = RECEIVE_HEADER_1;
                break;
            case RECEIVE_HEADER_1:
                if (new_byte == 0xAF)
                    next_state_ = RECEIVE_TIMESTAMP;
                else
                    next_state_ = RECEIVE_HEADER_0;
                break;
            case RECEIVE_TIMESTAMP:
                self->sync_data_[self->packet_index_++] = new_byte;
                if (self->packet_index_ == 4)
                {
                    next_state_ = RECEIVE_HEADER_0;
                    self->packet_index_ = 0;
                    self->new_timestamp_ = true;
                }
                else
                    next_state_ = RECEIVE_TIMESTAMP;
                break;
        }
        self->state_ = next_state_;
    }
    if (not self->new_timestamp_)
    {
        //restore_interrupts(interrupt_status);
        return;
    }
    // Apply new timestamp data.
    // Interpret 4-byte sequence as a little-endian uint32_t.
    // Add 1[s] per protocol spec since 4-byte sequence encodes previous second.
    uint32_t sec = *((uint32_t*)(self->sync_data_)) + 1;
    uint64_t curr_harp_us = uint64_t(sec) * 1'000'000 - HARP_SYNC_OFFSET_US;
    self->offset_us_64_ = ::time_us_64() - curr_harp_us;
    self->has_synced_ = true;
    self->new_timestamp_ = false;
    #ifdef DEBUG
    //printf("harp time: %llu [us] | offset: %lld\r\n", curr_harp_us, self->offset_us_64_);
    #endif
    // Cleanup.
    //restore_interrupts(interrupt_status);
}

