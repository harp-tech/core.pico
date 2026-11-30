#ifndef HARP_CH32H417_USB_CDC_H
#define HARP_CH32H417_USB_CDC_H
// Minimal USB CDC-ACM device driver for the CH32H417.
// Enumerates on the USB3 SuperSpeed controller (USBSS) and falls back to the
// USB2 High/Full-Speed controller (USBHS) on USB2-only hosts/cables, following
// WCH's USBSS CH372Device EVT example.
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    HARP_CH32_USB_SPEED_NONE = 0,
    HARP_CH32_USB_SPEED_FULL,
    HARP_CH32_USB_SPEED_HIGH,
    HARP_CH32_USB_SPEED_SUPER,
} harp_ch32_usb_speed_t;

/// Start the USB device (USBSS first, USBHS fallback).
void harp_ch32_usb_init(void);
/// Service USB transmissions. Call periodically from the main loop.
void harp_ch32_usb_task(void);

/// Number of received bytes available to read.
uint32_t harp_ch32_cdc_available(void);
/// Read up to \p bufsize received bytes. Returns the number of bytes read.
uint32_t harp_ch32_cdc_read(void* buffer, uint32_t bufsize);
/// True if the device is configured and the host asserted DTR.
bool harp_ch32_cdc_connected(void);
/// Queue bytes for transmission. Returns the number of bytes queued.
uint32_t harp_ch32_cdc_write(const void* buffer, uint32_t bufsize);
/// Queue one byte for transmission. Returns the number of bytes queued.
uint32_t harp_ch32_cdc_write_char(char ch);
/// Start transmitting queued bytes. Returns the number of bytes pending.
uint32_t harp_ch32_cdc_write_flush(void);
/// Free space in the transmit queue.
uint32_t harp_ch32_cdc_write_available(void);

/// Current bus speed (NONE if not configured).
harp_ch32_usb_speed_t harp_ch32_usb_speed(void);

#ifdef __cplusplus
}
#endif

#endif // HARP_CH32H417_USB_CDC_H
