#ifndef HARP_PLATFORM_PICO_H
#define HARP_PLATFORM_PICO_H
#include <stdint.h>
#include <cstring>
#include <arm_regs.h>
#include <tusb.h>

// Pico-specific includes.
#include <hardware/structs/timer.h>
#include <pico/divider.h> // for fast hardware division with remainder.
#include <hardware/timer.h>
#include <pico/unique_id.h>
#include <pico/bootrom.h>

inline constexpr uint8_t HARP_PLATFORM_CORE_ID[] = {'r', 'p', 'i'};

namespace harp::platform {
inline void usb_init() {tusb_init();}
inline void usb_task() {tud_task();}
inline uint32_t cdc_available()
{return tud_cdc_available();}
inline uint32_t cdc_read(void* buffer, uint32_t bufsize)
{return tud_cdc_read(buffer, bufsize);}
inline bool cdc_connected() {return tud_cdc_connected();}
inline uint32_t cdc_write_char(char ch)
{return tud_cdc_write_char(ch);}
inline uint32_t cdc_write(const void* buffer, uint32_t bufsize)
{return tud_cdc_write(buffer, bufsize);}
inline uint32_t cdc_write_flush()
{return tud_cdc_write_flush();}

#if defined(PICO_RP2040) || defined(PICO_RP2350)
#define HARP_PLATFORM_HAS_UNIQUE_ID (1)
#define HARP_PLATFORM_HAS_BOOTLOADER_RESET (1)

inline void get_unique_id(uint8_t id[8])
{
    pico_unique_board_id_t unique_id;
    pico_get_unique_board_id(&unique_id);
    memcpy(id, &(unique_id.id), sizeof(unique_id.id));
}

inline void reset_to_bootloader()
{reset_usb_boot(0,0);} // Does not return.
#endif

} // namespace harp::platform

#endif // HARP_PLATFORM_PICO_H
