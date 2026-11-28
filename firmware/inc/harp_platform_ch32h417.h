#ifndef HARP_PLATFORM_CH32H417_H
#define HARP_PLATFORM_CH32H417_H
#include <stdint.h>
#include <cstring>
#include <harp_ch32h417.h>
#include <harp_ch32h417_usb_cdc.h>

inline constexpr uint8_t HARP_PLATFORM_CORE_ID[] = {'w', 'c', 'h'};

namespace harp::platform {
inline void usb_init()
{
    harp_ch32_timebase_init();
    harp_ch32_usb_init();
}
inline void usb_task() {harp_ch32_usb_task();}
inline uint32_t cdc_available()
{return harp_ch32_cdc_available();}
inline uint32_t cdc_read(void* buffer, uint32_t bufsize)
{return harp_ch32_cdc_read(buffer, bufsize);}
inline bool cdc_connected()
{return harp_ch32_cdc_connected();}
inline uint32_t cdc_write_char(char ch)
{return harp_ch32_cdc_write_char(ch);}
inline uint32_t cdc_write(const void* buffer, uint32_t bufsize)
{return harp_ch32_cdc_write(buffer, bufsize);}
inline uint32_t cdc_write_flush()
{return harp_ch32_cdc_write_flush();}

#define HARP_PLATFORM_HAS_UNIQUE_ID (1)
#define HARP_PLATFORM_HAS_BOOTLOADER_RESET (1)

inline void get_unique_id(uint8_t id[8])
{harp_ch32_get_unique_id(id);}

inline void reset_to_bootloader()
{harp_ch32_reset_to_bootloader();} // Does not return.

} // namespace harp::platform

#endif // HARP_PLATFORM_CH32H417_H
