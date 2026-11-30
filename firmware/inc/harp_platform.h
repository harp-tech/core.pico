#ifndef HARP_PLATFORM_H
#define HARP_PLATFORM_H

// Selects the hardware abstraction used by the Harp Core.
// Each platform header provides:
//  - a global `uint64_t time_us_64()` (monotonic system time in [us]),
//  - harp::platform::usb_*() / cdc_*() wrappers for the
//    USB CDC serial link to the PC,
//  - HARP_PLATFORM_CORE_ID (the 3-byte R_CORE_ID value),
//  - HARP_PLATFORM_HAS_UNIQUE_ID and harp::platform::get_unique_id() if the
//    chip has a unique ID,
//  - HARP_PLATFORM_HAS_BOOTLOADER_RESET and
//    harp::platform::reset_to_bootloader() if the chip can reboot into its
//    bootloader.
#if defined(HARP_PLATFORM_CH32H417)
#include <harp_platform_ch32h417.h>
#else
#include <harp_platform_pico.h>
#endif

#endif // HARP_PLATFORM_H
