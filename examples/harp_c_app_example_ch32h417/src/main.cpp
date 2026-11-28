#include <cstring>
#include <harp_c_app.h>
#include <harp_synchronizer.h>
#include <core_registers.h>
#include <reg_types.h>

extern "C" void __libc_init_array(void);

// Create device name array.
const uint16_t who_am_i = 1234;
const semver_t fw_version {3, 0, 0};
const semver_t hw_version {1, 0, 0};
const uint8_t interface_hash[20] {0};

// Define register contents.
struct RegData
{
    volatile uint8_t test_byte;  // app register 0
    volatile uint32_t test_uint; // app register 1
} reg_data;

// Define register "specs."
RegSpec app_reg_specs[]
{
    RegSpec::U8(&reg_data.test_byte,
        HarpCore::read_reg_generic, HarpCore::write_reg_generic),
    RegSpec::U32(&reg_data.test_uint,
        HarpCore::read_reg_generic, HarpCore::write_reg_error) // read-only reg
};

const size_t app_reg_count = sizeof(app_reg_specs)/sizeof(RegSpec);


void app_reset()
{
    reg_data.test_byte = 0;
    reg_data.test_uint = 0;
}

void update_app_state()
{
    // If app registers update their states outside the read/write handler
    // functions, update them here.
    // (Called inside run() function.)
}

// Operation (OP) LED on PD2. The WCH EVB wires it active-low
// (3V3 -> resistor -> LED -> PD2). Set LED_ACTIVE_LOW to false for an LED
// wired from PD2 to GND.
#define LED_PORT (GPIOD)
#define LED_PIN (GPIO_Pin_2)
#define LED_ACTIVE_LOW (true)

void set_led(bool enabled)
{GPIO_WriteBit(LED_PORT, LED_PIN, (enabled != LED_ACTIVE_LOW) ? Bit_SET : Bit_RESET);}

bool get_led()
{return (GPIO_ReadOutputDataBit(LED_PORT, LED_PIN) == Bit_SET) != LED_ACTIVE_LOW;}

void led_init()
{
    harp_ch32_gpio_clock_enable(LED_PORT);
    set_led(false); // Set the output level before enabling the output.
    GPIO_InitTypeDef gpio_init{};
    gpio_init.GPIO_Pin = LED_PIN;
    gpio_init.GPIO_Mode = GPIO_Mode_Out_PP;
    gpio_init.GPIO_Speed = GPIO_Speed_Low;
    GPIO_Init(LED_PORT, &gpio_init);
}

// Route the synchronizer's USART interrupt to the HarpSynchronizer.
HARP_SYNC_USART_IRQ_HANDLER(USART3_IRQHandler)

int main()
{
    // Clocks must be configured before the Harp Core starts the USB stack.
    SystemInit();
    SystemAndCoreClockUpdate();
    // The WCH startup code does not run C++ static constructors.
    __libc_init_array();
    led_init();

    // Create Harp App.
    HarpCApp& app = HarpCApp::init(who_am_i, fw_version, hw_version,
                                   "Example C App",
                                   (const uint8_t*)GIT_HASH, // in CMakeLists.txt.
                                   interface_hash,
                                   app_reg_specs, app_reg_count,
                                   update_app_state, app_reset);
    app.set_op_led_fns(set_led, get_led);
    // Init Synchronizer on USART3 RX (PB11, AF7).
    HarpSynchronizer& sync = HarpSynchronizer::init(USART3, GPIOB, GPIO_Pin_11,
                                                    GPIO_AF7);
    app.set_synchronizer(&sync);
    while(true)
    {
        app.run();
    }
}
