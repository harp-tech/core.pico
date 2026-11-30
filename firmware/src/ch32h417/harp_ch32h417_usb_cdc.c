// USB CDC-ACM device driver for the CH32H417.
//
// The device starts on the USB3 SuperSpeed controller (USBSS). If SuperSpeed
// link training does not complete (USB2-only host, hub, or cable), the driver
// switches to the USB2 High-Speed/Full-Speed controller (USBHS). The link
// handling and USB3 -> USB2 fallback state machine follow WCH's
// EVT/EXAM/USBSS/DEVICE/CH372Device example.
//
// Endpoints:
//  - EP0: control (SS: 512 bytes, USB2: 64 bytes)
//  - EP1 IN (0x81): CDC notification (interrupt, never used)
//  - EP2 OUT (0x02) / EP2 IN (0x82): CDC data (bulk)
//
// Resources reserved by this driver: USBSS, USBHS, TIM12 and their interrupt
// handlers (USBSS_IRQHandler, USBSS_LINK_IRQHandler, USBHS_IRQHandler,
// TIM12_IRQHandler).
#include <harp_ch32h417_usb_cdc.h>
#include <harp_ch32h417.h>
#include <string.h>

/*---------------------------------------------------------------------------*/
/* Configuration                                                             */
/*---------------------------------------------------------------------------*/
#ifndef USBD_VID
#define USBD_VID (0x1A86) // WCH. Override with your own VID for production.
#endif

#ifndef USBD_PID
#define USBD_PID (0xFE0C) // Override with your own PID for production.
#endif

#ifndef USBD_MANUFACTURER
#define USBD_MANUFACTURER "Allen Institute"
#endif

#ifndef USBD_PRODUCT
#define USBD_PRODUCT "Harp Device"
#endif

#ifndef USBD_MAX_POWER_MA
#define USBD_MAX_POWER_MA (250)
#endif

#ifndef HARP_CH32_CDC_TX_BUFSIZE
#define HARP_CH32_CDC_TX_BUFSIZE (4096) // Must be a power of 2.
#endif

#if (HARP_CH32_CDC_TX_BUFSIZE & (HARP_CH32_CDC_TX_BUFSIZE - 1)) != 0
#error "HARP_CH32_CDC_TX_BUFSIZE must be a power of 2."
#endif

#define SS_EP0_SIZE         (512)
#define HS_EP0_SIZE         (64)
#define SS_BULK_MPS         (1024)
#define HS_BULK_MPS         (512)
#define FS_BULK_MPS         (64)
#define CDC_NOTIF_MPS       (8)
#define RX_NUM_BUFS         (2)

#define EP_NOTIF_IN         (0x81)
#define EP_DATA_OUT         (0x02)
#define EP_DATA_IN          (0x82)

#define STR_IDX_LANG        (0)
#define STR_IDX_MANUF       (1)
#define STR_IDX_PRODUCT     (2)
#define STR_IDX_SERIAL      (3)
#define STR_IDX_CDC         (4)

#define CDC_REQ_SET_LINE_CODING         (0x20)
#define CDC_REQ_GET_LINE_CODING         (0x21)
#define CDC_REQ_SET_CONTROL_LINE_STATE  (0x22)
#define CDC_REQ_SEND_BREAK              (0x23)

#define CONFIG_VALUE        (1)

// Hidden USBSS PHY configuration registers (from WCH's EVT).
#define USBSS_PHY_CFG_CR    (*((__IO uint32_t *)0x400341f8))
#define USBSS_PHY_CFG_DAT   (*((__IO uint32_t *)0x400341fc))

// USB3 Link Management Packet fields (from WCH's EVT).
#define LMP_HP              (0)
#define LMP_SUBTYPE_MASK    (0xf << 5)
#define LMP_SET_LINK_FUNC   (0x1 << 5)
#define LMP_U2_INACT_TOUT   (0x2 << 5)
#define LMP_PORT_CAP        (0x4 << 5)
#define LMP_PORT_CFG        (0x5 << 5)
#define LMP_PORT_CFG_RES    (0x6 << 5)
#define LMP_LINK_SPEED      (1 << 9)
#define LMP_NUM_HP_BUF      (4 << 0)
#define LMP_UP_STREAM       (2 << 16)
#define USBSS_U1_EXIT_TIME  (1 << 9)

/*---------------------------------------------------------------------------*/
/* State                                                                     */
/*---------------------------------------------------------------------------*/
typedef struct __attribute__((packed))
{
    uint8_t bmRequestType;
    uint8_t bRequest;
    uint16_t wValue;
    uint16_t wIndex;
    uint16_t wLength;
} setup_packet_t;

typedef enum
{
    ENUM_UNINIT = 0,
    ENUM_U3_INIT_FIRST,
    ENUM_U3_INIT_SECOND,
    ENUM_U2_INIT,
    ENUM_U2U3_SUCCESS,
} enum_state_t;

typedef enum
{
    MODE_NONE = 0,
    MODE_SS,
    MODE_HS,
} usb_mode_t;

static volatile enum_state_t s_enum_state = ENUM_UNINIT;
static volatile usb_mode_t s_mode = MODE_NONE;
static volatile harp_ch32_usb_speed_t s_speed = HARP_CH32_USB_SPEED_NONE;
static volatile bool s_configured = false;
static volatile bool s_dtr = false;
static volatile uint8_t s_config_value = 0;
static uint32_t s_chip_rev = 0;

// Control transfer state (shared by both controllers).
static const uint8_t* s_ep0_src;
static uint16_t s_ep0_remaining;
static bool s_ep0_zlp_pending;
static uint8_t s_ep0_request;
static uint8_t s_ep0_request_type;
static bool s_ep0_out_data_pending; // OUT data stage expected.
static bool s_set_address_pending;
static uint8_t s_set_address_value;
static bool s_set_isoch_delay_pending;
static uint16_t s_set_isoch_delay_value;
static bool s_u1_enabled;
static bool s_u2_enabled;

// CDC line coding: 115200 8N1 by default (not used by the hardware).
static uint8_t s_line_coding[7] = {0x00, 0xC2, 0x01, 0x00, 0x00, 0x00, 0x08};

// Buffers accessed by the USB DMA.
__attribute__((aligned(16))) static uint8_t s_ss_ep0_buf[SS_EP0_SIZE];
__attribute__((aligned(16))) static uint8_t s_hs_ep0_buf[HS_EP0_SIZE];
__attribute__((aligned(16))) static uint8_t s_rx_buf[RX_NUM_BUFS][SS_BULK_MPS];
__attribute__((aligned(16))) static uint8_t s_tx_dma_buf[SS_BULK_MPS];

// Scratch space for runtime-generated descriptors.
static uint8_t s_desc_buf[160];

// RX buffer bookkeeping. Buffers are either queued to the hardware (in
// completion order) or holding received data (in reception order).
static volatile uint8_t s_rx_hw_queue[RX_NUM_BUFS];
static volatile uint8_t s_rx_hw_head;
static volatile uint8_t s_rx_hw_count;
static volatile uint8_t s_rx_ready_queue[RX_NUM_BUFS];
static volatile uint8_t s_rx_ready_head;
static volatile uint8_t s_rx_ready_count;
static volatile uint16_t s_rx_len[RX_NUM_BUFS];
static volatile uint16_t s_rx_pos[RX_NUM_BUFS];

// TX ring buffer.
static uint8_t s_tx_ring[HARP_CH32_CDC_TX_BUFSIZE];
static volatile uint32_t s_tx_head; // write index (free-running)
static volatile uint32_t s_tx_tail; // read index (free-running)
static volatile bool s_tx_busy;

/*---------------------------------------------------------------------------*/
/* Helpers                                                                   */
/*---------------------------------------------------------------------------*/
static inline uint32_t irq_save(void)
{
    uint32_t state;
    __asm volatile ("csrrc %0, 0x800, %1" : "=r"(state) : "r"(0x88) : "memory");
    return state;
}

static inline void irq_restore(uint32_t state)
{
    __asm volatile ("csrs 0x800, %0" : : "r"(state & 0x88) : "memory");
}

static void usb_timer_init(void);
static void usb_timer_start(bool enable);
static void usbss_device_init(bool enable);
static void usbhs_device_init(bool enable);
static void usbss_endp_init(void);
static void usbhs_endp_init(void);

static void reset_cdc_state(void)
{
    s_configured = false;
    s_dtr = false;
    s_config_value = 0;
    s_speed = HARP_CH32_USB_SPEED_NONE;
    s_tx_busy = false;
    s_tx_tail = s_tx_head; // Drop unsent data.
    s_rx_hw_head = 0;
    s_rx_hw_count = 0;
    s_rx_ready_head = 0;
    s_rx_ready_count = 0;
    for (uint8_t i = 0; i < RX_NUM_BUFS; ++i)
    {
        s_rx_len[i] = 0;
        s_rx_pos[i] = 0;
    }
    s_u1_enabled = false;
    s_u2_enabled = false;
    s_set_address_pending = false;
    s_set_isoch_delay_pending = false;
    s_ep0_out_data_pending = false;
}

static uint16_t bulk_mps(void)
{
    switch (s_speed)
    {
        case HARP_CH32_USB_SPEED_SUPER: return SS_BULK_MPS;
        case HARP_CH32_USB_SPEED_HIGH: return HS_BULK_MPS;
        default: return FS_BULK_MPS;
    }
}

/*---------------------------------------------------------------------------*/
/* Descriptors                                                               */
/*---------------------------------------------------------------------------*/
static const uint8_t s_ss_device_desc[18] =
{
    18, USB_DESCR_TYP_DEVICE,
    0x00, 0x03,                     // bcdUSB 3.0
    0xEF, 0x02, 0x01,               // Misc / Common / IAD
    9,                              // bMaxPacketSize0 (2^9 = 512)
    (uint8_t)USBD_VID, (uint8_t)(USBD_VID >> 8),
    (uint8_t)USBD_PID, (uint8_t)(USBD_PID >> 8),
    0x00, 0x01,                     // bcdDevice 1.00
    STR_IDX_MANUF, STR_IDX_PRODUCT, STR_IDX_SERIAL,
    1,                              // bNumConfigurations
};

static const uint8_t s_hs_device_desc[18] =
{
    18, USB_DESCR_TYP_DEVICE,
    0x00, 0x02,                     // bcdUSB 2.0
    0xEF, 0x02, 0x01,               // Misc / Common / IAD
    HS_EP0_SIZE,
    (uint8_t)USBD_VID, (uint8_t)(USBD_VID >> 8),
    (uint8_t)USBD_PID, (uint8_t)(USBD_PID >> 8),
    0x00, 0x01,                     // bcdDevice 1.00
    STR_IDX_MANUF, STR_IDX_PRODUCT, STR_IDX_SERIAL,
    1,                              // bNumConfigurations
};

static const uint8_t s_device_qualifier_desc[10] =
{
    10, USB_DESCR_TYP_QUALIF,
    0x00, 0x02,
    0xEF, 0x02, 0x01,
    HS_EP0_SIZE,
    1,                              // bNumConfigurations
    0,
};

static const uint8_t s_ss_bos_desc[22] =
{
    // BOS descriptor
    0x05, USB_DESCR_TYP_BOS, 22, 0x00, 2,
    // USB 2.0 Extension (LPM supported)
    0x07, 0x10, 0x02, 0x06, 0x00, 0x00, 0x00,
    // SuperSpeed USB Device Capability
    0x0A, 0x10, 0x03, 0x00, 0x0E, 0x00, 0x01, 0x0A, 0xFF, 0x07,
};

static uint8_t* put_endpoint(uint8_t* p, uint8_t addr, uint8_t attr,
                             uint16_t mps, uint8_t interval, bool ss,
                             uint16_t ss_bytes_per_interval)
{
    *p++ = 7; *p++ = USB_DESCR_TYP_ENDP; *p++ = addr; *p++ = attr;
    *p++ = (uint8_t)mps; *p++ = (uint8_t)(mps >> 8); *p++ = interval;
    if (ss)
    {
        // SuperSpeed Endpoint Companion descriptor (no bursts).
        *p++ = 6; *p++ = 0x30; *p++ = 0; *p++ = 0;
        *p++ = (uint8_t)ss_bytes_per_interval;
        *p++ = (uint8_t)(ss_bytes_per_interval >> 8);
    }
    return p;
}

// Build the configuration descriptor for the given speed into s_desc_buf.
static uint16_t build_config_desc(harp_ch32_usb_speed_t speed, uint8_t type)
{
    const bool ss = (speed == HARP_CH32_USB_SPEED_SUPER);
    const uint16_t mps = ss ? SS_BULK_MPS
                            : (speed == HARP_CH32_USB_SPEED_HIGH) ? HS_BULK_MPS
                                                                  : FS_BULK_MPS;
    uint8_t* p = s_desc_buf;
    // Configuration
    *p++ = 9; *p++ = type; *p++ = 0; *p++ = 0; *p++ = 2; *p++ = CONFIG_VALUE;
    *p++ = 0; *p++ = 0x80;
    *p++ = ss ? (uint8_t)(USBD_MAX_POWER_MA / 8) : (uint8_t)(USBD_MAX_POWER_MA / 2);
    // Interface Association
    *p++ = 8; *p++ = 0x0B; *p++ = 0; *p++ = 2; *p++ = 0x02; *p++ = 0x02;
    *p++ = 0x00; *p++ = 0;
    // CDC Communication Interface
    *p++ = 9; *p++ = USB_DESCR_TYP_INTERF; *p++ = 0; *p++ = 0; *p++ = 1;
    *p++ = 0x02; *p++ = 0x02; *p++ = 0x00; *p++ = STR_IDX_CDC;
    // CDC Header, Call Management, ACM, Union functional descriptors.
    *p++ = 5; *p++ = 0x24; *p++ = 0x00; *p++ = 0x20; *p++ = 0x01;
    *p++ = 5; *p++ = 0x24; *p++ = 0x01; *p++ = 0x00; *p++ = 1;
    *p++ = 4; *p++ = 0x24; *p++ = 0x02; *p++ = 0x02;
    *p++ = 5; *p++ = 0x24; *p++ = 0x06; *p++ = 0; *p++ = 1;
    // Notification endpoint
    p = put_endpoint(p, EP_NOTIF_IN, 0x03, CDC_NOTIF_MPS,
                     ss ? 9 : (speed == HARP_CH32_USB_SPEED_HIGH) ? 9 : 16,
                     ss, CDC_NOTIF_MPS);
    // CDC Data Interface
    *p++ = 9; *p++ = USB_DESCR_TYP_INTERF; *p++ = 1; *p++ = 0; *p++ = 2;
    *p++ = 0x0A; *p++ = 0x00; *p++ = 0x00; *p++ = 0;
    p = put_endpoint(p, EP_DATA_OUT, 0x02, mps, 0, ss, 0);
    p = put_endpoint(p, EP_DATA_IN, 0x02, mps, 0, ss, 0);
    uint16_t total = (uint16_t)(p - s_desc_buf);
    s_desc_buf[2] = (uint8_t)total;
    s_desc_buf[3] = (uint8_t)(total >> 8);
    return total;
}

static uint16_t build_string_desc(uint8_t index)
{
    char serial[17];
    const char* str = NULL;
    uint8_t* p = s_desc_buf;
    if (index == STR_IDX_LANG)
    {
        p[0] = 4; p[1] = USB_DESCR_TYP_STRING; p[2] = 0x09; p[3] = 0x04;
        return 4;
    }
    switch (index)
    {
        case STR_IDX_MANUF: str = USBD_MANUFACTURER; break;
        case STR_IDX_PRODUCT: str = USBD_PRODUCT; break;
        case STR_IDX_CDC: str = "Board CDC"; break;
        case STR_IDX_SERIAL:
        {
            static const char hex[] = "0123456789ABCDEF";
            uint8_t id[8];
            harp_ch32_get_unique_id(id);
            for (uint8_t i = 0; i < 8; ++i)
            {
                serial[2 * i] = hex[id[i] >> 4];
                serial[2 * i + 1] = hex[id[i] & 0x0F];
            }
            serial[16] = '\0';
            str = serial;
            break;
        }
        default: return 0;
    }
    uint16_t len = 0;
    const uint16_t max_chars = (sizeof(s_desc_buf) - 2) / 2;
    for (; len < max_chars && str[len]; ++len)
    {
        p[2 + 2 * len] = (uint8_t)str[len];
        p[3 + 2 * len] = 0;
    }
    p[0] = (uint8_t)(2 + 2 * len);
    p[1] = USB_DESCR_TYP_STRING;
    return p[0];
}

/*---------------------------------------------------------------------------*/
/* RX/TX endpoint handling                                                   */
/*---------------------------------------------------------------------------*/
// Hand an RX buffer to the active controller. Call with IRQs disabled.
static void rx_queue_buffer(uint8_t buf)
{
    s_rx_hw_queue[(s_rx_hw_head + s_rx_hw_count) % RX_NUM_BUFS] = buf;
    ++s_rx_hw_count;
    if (s_mode == MODE_SS)
    {
        USBSSD->EP2_RX.UEP_RX_DMA = (uint32_t)s_rx_buf[buf];
        USBSSD->EP2_RX.UEP_RX_CHAIN_MAX_NUMP = 1;
    }
    else if ((s_mode == MODE_HS) && (s_rx_hw_count == 1))
    {
        // USBHS has a single RX DMA address. Re-arm a NAKing endpoint.
        USBHSD->UEP2_RX_DMA = (uint32_t)s_rx_buf[buf];
        USBHSD->UEP2_RX_CTRL = (USBHSD->UEP2_RX_CTRL & ~USBHS_UEP_R_RES_MASK)
                               | USBHS_UEP_R_RES_ACK;
    }
}

static void rx_queue_all_buffers(void)
{
    s_rx_hw_head = 0;
    s_rx_hw_count = 0;
    s_rx_ready_head = 0;
    s_rx_ready_count = 0;
    for (uint8_t i = 0; i < RX_NUM_BUFS; ++i)
    {
        s_rx_len[i] = 0;
        s_rx_pos[i] = 0;
        rx_queue_buffer(i);
    }
}

// Move the oldest hardware buffer to the ready queue. Called from the ISR.
static void rx_complete(uint16_t len)
{
    if (s_rx_hw_count == 0)
        return;
    uint8_t buf = s_rx_hw_queue[s_rx_hw_head];
    s_rx_hw_head = (s_rx_hw_head + 1) % RX_NUM_BUFS;
    --s_rx_hw_count;
    if (len == 0) // Zero-length packet. Give the buffer back.
    {
        rx_queue_buffer(buf);
        return;
    }
    s_rx_len[buf] = len;
    s_rx_pos[buf] = 0;
    s_rx_ready_queue[(s_rx_ready_head + s_rx_ready_count) % RX_NUM_BUFS] = buf;
    ++s_rx_ready_count;
}

// Start an IN transfer if idle. Call with IRQs disabled.
static void tx_start(void)
{
    if (s_tx_busy || !s_configured)
        return;
    uint32_t count = s_tx_head - s_tx_tail;
    if (count == 0)
        return;
    uint16_t mps = bulk_mps();
    uint32_t len = (count > mps) ? mps : count;
    // Avoid sending a max-packet-size packet as the final packet so that the
    // host never waits for a terminating zero-length packet.
    if ((len == mps) && (count == mps))
        len = mps - 1;
    for (uint32_t i = 0; i < len; ++i)
        s_tx_dma_buf[i] = s_tx_ring[(s_tx_tail + i) & (HARP_CH32_CDC_TX_BUFSIZE - 1)];
    s_tx_tail += len;
    s_tx_busy = true;
    if (s_mode == MODE_SS)
    {
        USBSSD->EP2_TX.UEP_TX_DMA = (uint32_t)s_tx_dma_buf;
        USBSSD->EP2_TX.UEP_TX_CHAIN_LEN = (uint16_t)len;
        USBSSD->EP2_TX.UEP_TX_CHAIN_EXP_NUMP = 1;
    }
    else
    {
        USBHSD->UEP2_TX_DMA = (uint32_t)s_tx_dma_buf;
        USBHSD->UEP2_TX_LEN = (uint16_t)len;
        USBHSD->UEP2_TX_CTRL = (USBHSD->UEP2_TX_CTRL & ~USBHS_UEP_T_RES_MASK)
                               | USBHS_UEP_T_RES_ACK;
    }
}

/*---------------------------------------------------------------------------*/
/* Control requests (shared)                                                 */
/*---------------------------------------------------------------------------*/
typedef enum
{
    SETUP_STALL = 0,
    SETUP_OK,
} setup_result_t;

static void set_configured(uint8_t config_value)
{
    s_config_value = config_value;
    s_configured = (config_value != 0);
    s_dtr = false;
    s_tx_busy = false;
    s_tx_tail = s_tx_head;
    // (Re)configuring resets the data endpoints.
    if (s_mode == MODE_SS)
    {
        USBSSD->EP2_TX.UEP_TX_CR = USBSS_EP_TX_CLR | USBSS_EP_TX_CHAIN_CLR;
        USBSSD->EP2_RX.UEP_RX_CR |= USBSS_EP_RX_CLR | USBSS_EP_RX_CHAIN_CLR;
    }
    else
    {
        USBHSD->UEP2_TX_CTRL = USBHS_UEP_T_TOG_DATA0 | USBHS_UEP_T_RES_NAK;
        USBHSD->UEP2_RX_CTRL = USBHS_UEP_R_TOG_DATA0 | USBHS_UEP_R_RES_NAK;
    }
    s_rx_hw_head = 0;
    s_rx_hw_count = 0;
    s_rx_ready_head = 0;
    s_rx_ready_count = 0;
    if (s_configured)
        rx_queue_all_buffers();
}

// Endpoint halt handling. Returns false for an invalid endpoint.
static bool endpoint_halt(uint8_t ep, bool halt)
{
    if ((ep & 0x7F) == 0)
        return true;
    if ((ep != EP_NOTIF_IN) && (ep != EP_DATA_IN) && (ep != EP_DATA_OUT))
        return false;
    if (s_mode == MODE_SS)
    {
        uint8_t n = (ep & 0x0F) - 1;
        if (ep & 0x80)
        {
            USBSS_EP_TX_TypeDef* tx = (USBSS_EP_TX_TypeDef*)(&USBSSD->EP1_TX + n * 2);
            if (halt)
                tx->UEP_TX_CR |= USBSS_EP_TX_HALT;
            else
            {
                tx->UEP_TX_CR = USBSS_EP_TX_CLR | USBSS_EP_TX_CHAIN_CLR;
                if (ep == EP_DATA_IN)
                    s_tx_busy = false;
            }
        }
        else
        {
            USBSS_EP_RX_TypeDef* rx = (USBSS_EP_RX_TypeDef*)(&USBSSD->EP1_RX + n * 2);
            if (halt)
                rx->UEP_RX_CR |= USBSS_EP_RX_HALT;
            else
            {
                rx->UEP_RX_CR |= USBSS_EP_RX_CLR | USBSS_EP_RX_CHAIN_CLR;
                // Clearing drops queued buffers. Re-queue them.
                uint8_t queued[RX_NUM_BUFS];
                uint8_t count = s_rx_hw_count;
                for (uint8_t i = 0; i < count; ++i)
                    queued[i] = s_rx_hw_queue[(s_rx_hw_head + i) % RX_NUM_BUFS];
                s_rx_hw_head = 0;
                s_rx_hw_count = 0;
                for (uint8_t i = 0; i < count; ++i)
                    rx_queue_buffer(queued[i]);
            }
        }
    }
    else
    {
        if (ep == EP_DATA_IN)
        {
            if (halt)
                USBHSD->UEP2_TX_CTRL = (USBHSD->UEP2_TX_CTRL & ~USBHS_UEP_T_RES_MASK)
                                       | USBHS_UEP_T_RES_STALL;
            else
            {
                USBHSD->UEP2_TX_CTRL = USBHS_UEP_T_TOG_DATA0 | USBHS_UEP_T_RES_NAK;
                s_tx_busy = false;
            }
        }
        else if (ep == EP_DATA_OUT)
        {
            if (halt)
                USBHSD->UEP2_RX_CTRL = (USBHSD->UEP2_RX_CTRL & ~USBHS_UEP_R_RES_MASK)
                                       | USBHS_UEP_R_RES_STALL;
            else
                USBHSD->UEP2_RX_CTRL = USBHS_UEP_R_TOG_DATA0
                                       | (s_rx_hw_count ? USBHS_UEP_R_RES_ACK
                                                        : USBHS_UEP_R_RES_NAK);
        }
        else // EP_NOTIF_IN
        {
            USBHSD->UEP1_TX_CTRL = USBHS_UEP_T_TOG_DATA0
                                   | (halt ? USBHS_UEP_T_RES_STALL
                                           : USBHS_UEP_T_RES_NAK);
        }
    }
    return true;
}

static bool endpoint_is_halted(uint8_t ep)
{
    if ((ep & 0x7F) == 0)
        return false;
    if (s_mode == MODE_SS)
    {
        uint8_t n = (ep & 0x0F) - 1;
        if (ep & 0x80)
            return ((USBSS_EP_TX_TypeDef*)(&USBSSD->EP1_TX + n * 2))->UEP_TX_CR
                   & USBSS_EP_TX_HALT;
        return ((USBSS_EP_RX_TypeDef*)(&USBSSD->EP1_RX + n * 2))->UEP_RX_CR
               & USBSS_EP_RX_HALT;
    }
    if (ep == EP_DATA_IN)
        return (USBHSD->UEP2_TX_CTRL & USBHS_UEP_T_RES_MASK) == USBHS_UEP_T_RES_STALL;
    if (ep == EP_DATA_OUT)
        return (USBHSD->UEP2_RX_CTRL & USBHS_UEP_R_RES_MASK) == USBHS_UEP_R_RES_STALL;
    if (ep == EP_NOTIF_IN)
        return (USBHSD->UEP1_TX_CTRL & USBHS_UEP_T_RES_MASK) == USBHS_UEP_T_RES_STALL;
    return false;
}

// Process a SETUP packet. On success, the IN data (if any) is described by
// s_ep0_src / s_ep0_remaining (already clamped to wLength).
static setup_result_t handle_setup(const setup_packet_t* setup, uint8_t* ep0_buf)
{
    const bool ss = (s_mode == MODE_SS);
    const uint8_t type = setup->bmRequestType & USB_REQ_TYP_MASK;
    const uint8_t recipient = setup->bmRequestType & USB_REQ_RECIP_MASK;
    const uint8_t* src = NULL;
    uint16_t len = 0;

    s_ep0_request = setup->bRequest;
    s_ep0_request_type = setup->bmRequestType;
    s_ep0_out_data_pending = false;
    s_set_address_pending = false;
    s_set_isoch_delay_pending = false;

    if (type == USB_REQ_TYP_CLASS)
    {
        if (recipient != USB_REQ_RECIP_INTERF)
            return SETUP_STALL;
        switch (setup->bRequest)
        {
            case CDC_REQ_SET_LINE_CODING:
                if (setup->wLength == 0)
                    return SETUP_STALL;
                s_ep0_out_data_pending = true;
                break;
            case CDC_REQ_GET_LINE_CODING:
                src = s_line_coding;
                len = sizeof(s_line_coding);
                break;
            case CDC_REQ_SET_CONTROL_LINE_STATE:
                s_dtr = (setup->wValue & 0x01) != 0;
                break;
            case CDC_REQ_SEND_BREAK:
                break;
            default:
                return SETUP_STALL;
        }
    }
    else if (type == USB_REQ_TYP_STANDARD)
    {
        switch (setup->bRequest)
        {
            case USB_GET_DESCRIPTOR:
                switch ((uint8_t)(setup->wValue >> 8))
                {
                    case USB_DESCR_TYP_DEVICE:
                        src = ss ? s_ss_device_desc : s_hs_device_desc;
                        len = 18;
                        break;
                    case USB_DESCR_TYP_CONFIG:
                        len = build_config_desc(s_speed, USB_DESCR_TYP_CONFIG);
                        src = s_desc_buf;
                        break;
                    case USB_DESCR_TYP_SPEED: // Other-speed configuration.
                        if (ss)
                            return SETUP_STALL;
                        len = build_config_desc(
                                (s_speed == HARP_CH32_USB_SPEED_HIGH)?
                                    HARP_CH32_USB_SPEED_FULL
                                    : HARP_CH32_USB_SPEED_HIGH,
                                USB_DESCR_TYP_SPEED);
                        src = s_desc_buf;
                        break;
                    case USB_DESCR_TYP_STRING:
                        len = build_string_desc((uint8_t)setup->wValue);
                        if (len == 0)
                            return SETUP_STALL;
                        src = s_desc_buf;
                        break;
                    case USB_DESCR_TYP_QUALIF:
                        if (ss)
                            return SETUP_STALL;
                        src = s_device_qualifier_desc;
                        len = sizeof(s_device_qualifier_desc);
                        break;
                    case USB_DESCR_TYP_BOS:
                        if (!ss) // USB 2.0 device: no BOS.
                            return SETUP_STALL;
                        src = s_ss_bos_desc;
                        len = sizeof(s_ss_bos_desc);
                        break;
                    default:
                        return SETUP_STALL;
                }
                break;
            case USB_SET_ADDRESS:
                s_set_address_pending = true;
                s_set_address_value = (uint8_t)(setup->wValue & 0x7F);
                break;
            case USB_GET_CONFIGURATION:
                ep0_buf[0] = s_config_value;
                src = ep0_buf;
                len = 1;
                break;
            case USB_SET_CONFIGURATION:
            {
                uint8_t value = (uint8_t)setup->wValue;
                if ((value != 0) && (value != CONFIG_VALUE))
                    return SETUP_STALL;
                if (ss && (value != s_config_value))
                {
                    s_u1_enabled = false;
                    s_u2_enabled = false;
                }
                set_configured(value);
                if (!ss && value)
                    s_enum_state = ENUM_U2U3_SUCCESS;
                break;
            }
            case USB_GET_INTERFACE:
                ep0_buf[0] = 0;
                src = ep0_buf;
                len = 1;
                break;
            case USB_SET_INTERFACE:
                if (setup->wValue != 0)
                    return SETUP_STALL;
                break;
            case USB_GET_STATUS:
                ep0_buf[0] = 0;
                ep0_buf[1] = 0;
                if (recipient == USB_REQ_RECIP_ENDP)
                    ep0_buf[0] = endpoint_is_halted((uint8_t)setup->wIndex);
                else if ((recipient == USB_REQ_RECIP_DEVICE) && ss)
                    ep0_buf[0] = (uint8_t)((s_u2_enabled << 3) | (s_u1_enabled << 2));
                src = ep0_buf;
                len = 2;
                break;
            case USB_CLEAR_FEATURE:
            case USB_SET_FEATURE:
            {
                const bool set = (setup->bRequest == USB_SET_FEATURE);
                const uint8_t feature = (uint8_t)setup->wValue;
                if (recipient == USB_REQ_RECIP_ENDP)
                {
                    if (feature != USB_REQ_FEAT_ENDP_HALT)
                        return SETUP_STALL;
                    if (!endpoint_halt((uint8_t)setup->wIndex, set))
                        return SETUP_STALL;
                }
                else if ((recipient == USB_REQ_RECIP_DEVICE) && ss
                         && (feature == USB_U1_ENABLE))
                {
                    if (set && !s_configured)
                        return SETUP_STALL;
                    if (set) USBSSD->LINK_CFG |= LINK_U1_ALLOW;
                    else USBSSD->LINK_CFG &= ~LINK_U1_ALLOW;
                    s_u1_enabled = set;
                }
                else if ((recipient == USB_REQ_RECIP_DEVICE) && ss
                         && (feature == USB_U2_ENABLE))
                {
                    if (set && !s_configured)
                        return SETUP_STALL;
                    if (set) USBSSD->LINK_CFG |= LINK_U2_ALLOW;
                    else USBSSD->LINK_CFG &= ~LINK_U2_ALLOW;
                    s_u2_enabled = set;
                }
                else if ((recipient == USB_REQ_RECIP_INTERF) && ss)
                {
                    // Function suspend: accept.
                }
                else
                    return SETUP_STALL;
                break;
            }
            case USB_SET_SEL:
                if (!ss)
                    return SETUP_STALL;
                s_ep0_out_data_pending = (setup->wLength != 0);
                break;
            case USB_SET_ISOCH_DLY:
                if (!ss)
                    return SETUP_STALL;
                s_set_isoch_delay_pending = true;
                s_set_isoch_delay_value = setup->wValue;
                break;
            default:
                return SETUP_STALL;
        }
    }
    else
        return SETUP_STALL;

    if (len > setup->wLength)
        len = setup->wLength;
    s_ep0_src = src;
    s_ep0_remaining = len;
    return SETUP_OK;
}

// Handle the OUT data stage payload of a control transfer.
static void handle_ep0_out_data(const uint8_t* data, uint16_t len)
{
    if (((s_ep0_request_type & USB_REQ_TYP_MASK) == USB_REQ_TYP_CLASS)
        && (s_ep0_request == CDC_REQ_SET_LINE_CODING))
    {
        if (len > sizeof(s_line_coding))
            len = sizeof(s_line_coding);
        memcpy(s_line_coding, data, len);
    }
}

/*---------------------------------------------------------------------------*/
/* USBSS (USB3 SuperSpeed) controller                                        */
/*---------------------------------------------------------------------------*/
static void usbss_phy_cfg(uint8_t addr, uint16_t data)
{
    USBSS_PHY_CFG_CR = (1u << 23) | ((uint32_t)addr << 16) | data;
    USBSS_PHY_CFG_DAT = 0x01;
}

static void usbss_rcc_init(bool enable)
{
    if (enable)
    {
        RCC->CTLR |= (uint32_t)RCC_USBSS_PLLON;
        while ((RCC->CTLR & (uint32_t)RCC_USBSS_PLLRDY) != (uint32_t)RCC_USBSS_PLLRDY);
        RCC_HBPeriphClockCmd(RCC_HBPeriph_USBSS, ENABLE);
        RCC_PIPECmd(ENABLE);
        RCC_UTMIcmd(ENABLE);
        RCC_USBSS_PLLCmd(ENABLE);
    }
    else
    {
        RCC_HBPeriphClockCmd(RCC_HBPeriph_USBSS, DISABLE);
        RCC_UTMIcmd(DISABLE);
        RCC_PIPECmd(DISABLE);
        if ((RCC->PLLCFGR & RCC_SYSPLL_SEL) != RCC_SYSPLL_USBSS)
            RCC_USBSS_PLLCmd(DISABLE);
    }
}

static void usbss_endp_init(void)
{
    USBSSD->USB_CONTROL |= USBSS_USB_CLR_ALL;
    USBSSD->USB_CONTROL &= ~USBSS_USB_CLR_ALL;
    USBSSD->UEP_TX_EN = USBSS_EP1_TX_EN | USBSS_EP2_TX_EN;
    USBSSD->UEP_RX_EN = USBSS_EP2_RX_EN;
    USBSSD->UEP0_TX_CTRL = 0;
    USBSSD->UEP0_RX_CTRL = 0;
    USBSSD->UEP0_TX_DMA = (uint32_t)s_ss_ep0_buf;
    USBSSD->UEP0_RX_DMA = (uint32_t)s_ss_ep0_buf;
}

static void usbss_bus_reset(void)
{
    USBSSD->USB_CONTROL |= USBSS_FORCE_RST;
    USBSSD->USB_STATUS = USBSS_UIF_TRANSFER;
    USBSSD->USB_CONTROL = USBSS_UIE_TRANSFER | USBSS_UDIE_SETUP
                          | USBSS_UDIE_STATUS | USBSS_DMA_EN | USBSS_SETUP_FLOW;
    usbss_endp_init();
    if (s_mode == MODE_SS)
    {
        reset_cdc_state();
        s_speed = HARP_CH32_USB_SPEED_SUPER;
    }
}

static void usbss_device_init(bool enable)
{
    if (enable)
    {
        usbss_rcc_init(true);
        USBSSD->LINK_CFG = LINK_RX_EQ_EN | LINK_TX_DEEMPH_MASK | LINK_PHY_RESET;
        USBSSD->LINK_CTRL = LINK_P2_MODE | LINK_GO_DISABLED;
        USBSSD->LINK_CFG = LINK_RX_EQ_EN | LINK_TX_DEEMPH_MASK | LINK_LTSSM_MODE
                           | LINK_TOUT_MODE;
        USBSSD->LINK_CFG |= LINK_U1_PING_EN;
        USBSSD->LINK_LPM_CR |= LINK_LPM_EN;
        USBSSD->LINK_CFG |= LINK_RX_TERM_EN;
        USBSSD->LINK_U1_EXIT_CFG |= USBSS_U1_EXIT_TIME;
        USBSSD->LINK_INT_CTRL = LINK_IE_TX_LMP | LINK_IE_RX_LMP
                                | LINK_IE_RX_LMP_TOUT | LINK_IE_STATE_CHG
                                | LINK_IE_WARM_RST | LINK_IE_TERM_PRES;
        if (s_chip_rev >= 3)
            USBSSD->LINK_INT_CTRL |= LINK_IE_RX_SET_FC;
        USBSSD->LINK_CTRL = LINK_P2_MODE;
        USBSSD->LINK_U1_WKUP_TMR = 120;
        USBSSD->LINK_U1_WKUP_FILTER = 50;
        USBSSD->LINK_U2_WKUP_FILTER = 0;
        USBSSD->LINK_U3_WKUP_FILTER = 0;
        usbss_bus_reset();
        // PHY tuning (from WCH's EVT).
        usbss_phy_cfg(0x03, 0x7c12);
        usbss_phy_cfg(0x0D, 0x79AA);
        usbss_phy_cfg(0x15, 0x4430);
        usbss_phy_cfg(0x13, 0x0010);
        usbss_phy_cfg(0x11, 0x0501);
        (*((__IO uint32_t *)0x5003C018)) = 0xB0054000;
        NVIC_EnableIRQ(USBSS_IRQn);
        NVIC_EnableIRQ(USBSS_LINK_IRQn);
    }
    else
    {
        NVIC_DisableIRQ(USBSS_LINK_IRQn);
        NVIC_DisableIRQ(USBSS_IRQn);
        USBSSD->USB_CONTROL = USBSS_FORCE_RST;
        USBSSD->LINK_CFG |= LINK_PHY_RESET | U3_LINK_RESET;
        harp_ch32_delay_us(100);
        USBSSD->USB_CONTROL &= ~USBSS_FORCE_RST;
        USBSSD->LINK_CFG &= ~(LINK_PHY_RESET | U3_LINK_RESET);
        usbss_rcc_init(false);
        if (s_mode == MODE_SS)
        {
            reset_cdc_state();
            s_mode = MODE_NONE;
        }
    }
}

static void usbss_ep0_send_chunk(uint32_t seq_flags)
{
    uint16_t len = (s_ep0_remaining > SS_EP0_SIZE) ? SS_EP0_SIZE : s_ep0_remaining;
    if (s_ep0_src != s_ss_ep0_buf)
        memcpy(s_ss_ep0_buf, s_ep0_src, len);
    s_ep0_src += len;
    s_ep0_remaining -= len;
    USBSSD->UEP0_TX_CTRL = USBSS_EP0_TX_DPH | len | seq_flags;
    USBSSD->UEP0_TX_CTRL |= USBSS_EP0_TX_ERDY;
}

static void usbss_link_handler(void)
{
    static bool link_low_power = false;
    uint32_t link_state = USBSSD->LINK_STATUS & LINK_STATE_MASK;
    uint32_t link_int = USBSSD->LINK_INT_FLAG;

    if ((s_chip_rev >= 3) && (link_int & LINK_IF_RX_SET_FC))
    {
        USBSSD->LINK_INT_FLAG = LINK_IF_RX_SET_FC;
        if (USBSSD->LINK_LMP_PORT_CAP & FORCE_PM)
            USBSSD->LINK_CFG |= LINK_U1_ALLOW | LINK_U2_ALLOW;
        else
            USBSSD->LINK_CFG &= ~(LINK_U1_ALLOW | LINK_U2_ALLOW);
    }

    if (link_int & LINK_IF_STATE_CHG)
    {
        USBSSD->LINK_INT_FLAG = LINK_IF_STATE_CHG;
        switch (link_state)
        {
            case LINK_STATE_RXDET:
                s_u1_enabled = false;
                s_u2_enabled = false;
                break;
            case LINK_STATE_RECOVERY:
                if (link_low_power)
                {
                    link_low_power = false;
                    harp_ch32_delay_us(100);
                    usbss_phy_cfg(0x12, 0x67c8);
                }
                break;
            case LINK_STATE_DISABLE:
                USBSSD->LINK_CTRL &= ~LINK_GO_DISABLED;
                if (s_enum_state == ENUM_UNINIT)
                {
                    s_enum_state = ENUM_U3_INIT_FIRST;
                    usb_timer_start(true);
                }
                else if (s_enum_state == ENUM_U3_INIT_SECOND)
                {
                    s_enum_state = ENUM_U2_INIT;
                    usbhs_device_init(false);
                    usb_timer_start(true);
                }
                else if (s_enum_state == ENUM_U2U3_SUCCESS)
                {
                    s_enum_state = ENUM_UNINIT;
                    usbhs_device_init(true);
                }
                break;
            case LINK_STATE_U1:
            case LINK_STATE_U2:
            case LINK_STATE_U3:
                link_low_power = true;
                usbss_phy_cfg(0x12, 0x67c8 & ~(1u << 9));
                break;
            case LINK_STATE_HOTRST:
                usbss_bus_reset();
                USBSSD->LINK_CTRL &= ~LINK_HOT_RESET;
                break;
            case LINK_STATE_INACTIVE:
                s_enum_state = ENUM_U3_INIT_FIRST;
                usbhs_device_init(true);
                break;
            default:
                break;
        }
    }
    else if (link_int & LINK_IF_TERM_PRES)
    {
        USBSSD->LINK_INT_FLAG = LINK_IF_TERM_PRES;
    }
    else if (link_int & LINK_IF_RX_LMP_TOUT)
    {
        USBSSD->LINK_INT_FLAG = LINK_IF_RX_LMP_TOUT;
        USBSSD->LINK_CTRL |= LINK_GO_DISABLED;
        USBSSD->LINK_CTRL |= LINK_GO_RX_DET;
    }
    else if (link_int & LINK_IF_TX_LMP)
    {
        USBSSD->LINK_INT_FLAG = LINK_IF_TX_LMP;
        USBSSD->LINK_LMP_TX_DATA0 = LMP_LINK_SPEED | LMP_PORT_CAP | LMP_HP;
        USBSSD->LINK_LMP_TX_DATA1 = LMP_UP_STREAM | LMP_NUM_HP_BUF;
        USBSSD->LINK_LMP_TX_DATA2 = 0x0;
    }
    else if (link_int & LINK_IF_RX_LMP)
    {
        USBSSD->LINK_INT_FLAG = LINK_IF_RX_LMP;
        uint32_t data0 = USBSSD->LINK_LMP_RX_DATA0;
        uint32_t subtype = data0 & LMP_SUBTYPE_MASK;
        if ((subtype == LMP_PORT_CFG)
            && (USBSSD->LINK_LMP_PORT_CAP & LINK_LMP_RX_CAP_VLD))
        {
            USBSSD->LINK_LMP_TX_DATA0 = LMP_LINK_SPEED | LMP_PORT_CFG_RES | LMP_HP;
            USBSSD->LINK_LMP_TX_DATA1 = 0x0;
            USBSSD->LINK_LMP_TX_DATA2 = 0x0;
            USBSSD->LINK_LMP_PORT_CAP |= LINK_LMP_TX_CAP_VLD;
            // SuperSpeed link established.
            s_enum_state = ENUM_U2U3_SUCCESS;
            usb_timer_start(false);
            usbhs_device_init(false);
            s_mode = MODE_SS;
            s_speed = HARP_CH32_USB_SPEED_SUPER;
        }
        else if (subtype == LMP_U2_INACT_TOUT)
        {
            USBSSD->LINK_U2_INACT_TIMER = (data0 >> 9) & 0xff;
        }
        else if ((subtype == LMP_SET_LINK_FUNC) && (s_chip_rev < 3))
        {
            if (data0 & (0x02 << 9))
            {
                USBSSD->LINK_CFG |= LINK_U1_ALLOW | LINK_U2_ALLOW;
                s_u1_enabled = true;
                s_u2_enabled = true;
            }
            else
            {
                USBSSD->LINK_CFG &= ~(LINK_U1_ALLOW | LINK_U2_ALLOW);
                s_u1_enabled = false;
                s_u2_enabled = false;
            }
        }
    }
    else if (link_int & LINK_IF_WARM_RST)
    {
        USBSSD->LINK_INT_FLAG = LINK_IF_WARM_RST;
        if (USBSSD->LINK_STATUS & LINK_RX_WARM_RST)
        {
            usbss_bus_reset();
            USBSSD->LINK_CTRL |= LINK_GO_DISABLED;
            __asm volatile ("nop\n nop\n nop\n nop");
            USBSSD->LINK_CTRL &= ~LINK_GO_DISABLED;
        }
    }
}

static void usbss_irq_handler(void)
{
    uint32_t status = USBSSD->USB_STATUS;
    if ((status & USBSS_UDIF_SETUP) && !(status & USBSS_UDIF_STATUS))
    {
        setup_packet_t setup;
        memcpy(&setup, s_ss_ep0_buf, sizeof(setup));
        if (handle_setup(&setup, s_ss_ep0_buf) == SETUP_STALL)
        {
            USBSSD->UEP0_TX_CTRL = USBSS_EP0_TX_STALL;
            USBSSD->UEP0_RX_CTRL = USBSS_EP0_RX_ERDY | USBSS_EP0_RX_STALL;
        }
        else if (setup.bmRequestType & 0x80) // IN request
        {
            if (s_ep0_remaining == 0)
                USBSSD->UEP0_RX_CTRL = USBSS_EP0_RX_ERDY | USBSS_EP0_RX_ACK;
            else
                usbss_ep0_send_chunk(0);
        }
        else // OUT request
        {
            if (!s_ep0_out_data_pending)
            {
                USBSSD->UEP0_TX_CTRL = USBSS_EP0_TX_DPH;
                USBSSD->UEP0_TX_CTRL |= USBSS_EP0_TX_ERDY;
            }
            USBSSD->UEP0_RX_CTRL = USBSS_EP0_RX_ERDY | USBSS_EP0_RX_ACK;
        }
        USBSSD->USB_STATUS = USBSS_UDIF_SETUP;
    }
    else if (status & USBSS_UDIF_STATUS)
    {
        USBSSD->USB_STATUS = USBSS_UDIF_STATUS;
        if (s_set_address_pending)
        {
            USBSSD->USB_CONTROL = (USBSSD->USB_CONTROL & 0x00ffffff)
                                  | ((uint32_t)s_set_address_value << 24);
            s_set_address_pending = false;
        }
        else if (s_set_isoch_delay_pending)
        {
            USBSSD->LINK_ISO_DLY = s_set_isoch_delay_value;
            s_set_isoch_delay_pending = false;
        }
        USBSSD->UEP0_TX_CTRL = 0;
        USBSSD->UEP0_RX_CTRL = 0;
    }
    else if (status & USBSS_UIF_TRANSFER)
    {
        uint8_t ep = (uint8_t)((status & USBSS_EP_ID_MASK) >> 8);
        bool in = (status & USBSS_EP_DIR_MASK) != 0;
        if (in)
        {
            if (ep == 0)
            {
                if (s_ep0_remaining == 0)
                {
                    USBSSD->UEP0_TX_CTRL = USBSS_EP0_TX_DPH;
                    USBSSD->UEP0_RX_CTRL = USBSS_EP0_RX_ERDY | USBSS_EP0_RX_ACK;
                }
                else
                {
                    uint32_t seq = (((USBSSD->UEP0_TX_CTRL >> 16) & 0x1F) + 1) << 16;
                    usbss_ep0_send_chunk(seq);
                }
            }
            else if (ep == 1)
            {
                USBSSD->EP1_TX.UEP_TX_CHAIN_ST |= USBSS_EP_TX_CHAIN_IF;
            }
            else if (ep == 2)
            {
                USBSSD->EP2_TX.UEP_TX_CHAIN_ST |= USBSS_EP_TX_CHAIN_IF;
                s_tx_busy = false;
                tx_start();
            }
        }
        else
        {
            if (ep == 0)
            {
                if (s_ep0_out_data_pending)
                {
                    s_ep0_out_data_pending = false;
                    handle_ep0_out_data(s_ss_ep0_buf, 7);
                }
                USBSSD->UEP0_RX_CTRL = USBSS_EP0_RX_ERDY | USBSS_EP0_RX_ACK;
            }
            else if (ep == 2)
            {
                uint16_t nump = USBSSD->EP2_RX.UEP_RX_CHAIN_NUMP;
                uint16_t last = USBSSD->EP2_RX.UEP_RX_CHAIN_LEN;
                uint32_t len = (nump > 1) ? ((nump - 1) * SS_BULK_MPS + last) : last;
                if (len > SS_BULK_MPS)
                    len = SS_BULK_MPS;
                USBSSD->EP2_RX.UEP_RX_CHAIN_ST |= USBSS_EP_RX_CHAIN_IF;
                rx_complete((uint16_t)len);
            }
        }
    }
}

void USBSS_IRQHandler(void) HARP_CH32_INTERRUPT;
void USBSS_IRQHandler(void)
{
    usbss_irq_handler();
}

void USBSS_LINK_IRQHandler(void) HARP_CH32_INTERRUPT;
void USBSS_LINK_IRQHandler(void)
{
    usbss_link_handler();
}

/*---------------------------------------------------------------------------*/
/* USBHS (USB2 High-Speed/Full-Speed) controller                             */
/*---------------------------------------------------------------------------*/
static void usbhs_rcc_init(bool enable)
{
    if (enable)
    {
        if ((RCC->PLLCFGR & RCC_SYSPLL_SEL) != RCC_SYSPLL_USBHS)
        {
            // 480MHz USBHS PLL from a 25MHz HSE.
            RCC_USBHS_PLLCmd(DISABLE);
            RCC_USBHSPLLCLKConfig(RCC_USBHSPLLSource_HSE);
            RCC_USBHSPLLReferConfig(RCC_USBHSPLLRefer_25M);
            RCC_USBHSPLLClockSourceDivConfig(RCC_USBHSPLL_IN_Div1);
            RCC_USBHS_PLLCmd(ENABLE);
            while (!(RCC->CTLR & RCC_USBHS_PLLRDY));
        }
        RCC_UTMIcmd(ENABLE);
        RCC_HBPeriphClockCmd(RCC_HBPeriph_USBHS, ENABLE);
    }
    else
    {
        RCC_HBPeriphClockCmd(RCC_HBPeriph_USBHS, DISABLE);
        RCC_UTMIcmd(DISABLE);
        if ((RCC->PLLCFGR & RCC_SYSPLL_SEL) != RCC_SYSPLL_USBHS)
            RCC_USBHS_PLLCmd(DISABLE);
    }
}

static void usbhs_endp_init(void)
{
    USBHSD->UEP_TX_EN = USBHS_UEP0_T_EN | USBHS_UEP1_T_EN | USBHS_UEP2_T_EN;
    USBHSD->UEP_RX_EN = USBHS_UEP0_R_EN | USBHS_UEP2_R_EN;
    USBHSD->UEP_TX_TOG_AUTO = USBHS_UEP1_T_EN | USBHS_UEP2_T_EN;
    USBHSD->UEP_RX_TOG_AUTO = USBHS_UEP2_R_EN;
    USBHSD->UEP0_MAX_LEN = HS_EP0_SIZE;
    USBHSD->UEP1_MAX_LEN = CDC_NOTIF_MPS;
    USBHSD->UEP2_MAX_LEN = HS_BULK_MPS;
    USBHSD->UEP0_DMA = (uint32_t)s_hs_ep0_buf;
    USBHSD->UEP1_TX_DMA = (uint32_t)s_tx_dma_buf;
    USBHSD->UEP2_TX_DMA = (uint32_t)s_tx_dma_buf;
    USBHSD->UEP2_RX_DMA = (uint32_t)s_rx_buf[0];
    USBHSD->UEP0_TX_LEN = 0;
    USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_RES_ACK;
    USBHSD->UEP1_TX_LEN = 0;
    USBHSD->UEP1_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP2_TX_LEN = 0;
    USBHSD->UEP2_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP2_RX_CTRL = USBHS_UEP_R_RES_NAK; // ACK once buffers are queued.
}

static void usbhs_device_init(bool enable)
{
    if (enable)
    {
        usbhs_rcc_init(true);
        USBHSD->CONTROL = USBHS_UD_RST_LINK | USBHS_UD_PHY_SUSPENDM;
        USBHSD->INT_EN = USBHS_UDIE_BUS_RST | USBHS_UDIE_SUSPEND
                         | USBHS_UDIE_BUS_SLEEP | USBHS_UDIE_LPM_ACT
                         | USBHS_UDIE_TRANSFER | USBHS_UDIE_LINK_RDY;
        usbhs_endp_init();
        USBHSD->BASE_MODE = USBHS_UD_SPEED_HIGH;
        USBHSD->CONTROL = USBHS_UD_DEV_EN | USBHS_UD_DMA_EN | USBHS_UD_LPM_EN
                          | USBHS_UD_PHY_SUSPENDM;
        reset_cdc_state();
        s_mode = MODE_HS;
        NVIC_EnableIRQ(USBHS_IRQn);
    }
    else
    {
        USBHSD->CONTROL = USBHS_UD_RST_SIE | USBHS_UD_RST_LINK;
        NVIC_DisableIRQ(USBHS_IRQn);
        usbhs_rcc_init(false);
        if (s_mode == MODE_HS)
        {
            reset_cdc_state();
            s_mode = MODE_NONE;
        }
    }
}

static void usbhs_ep0_send_chunk(void)
{
    uint16_t len = (s_ep0_remaining > HS_EP0_SIZE) ? HS_EP0_SIZE : s_ep0_remaining;
    if (len && (s_ep0_src != s_hs_ep0_buf))
        memcpy(s_hs_ep0_buf, s_ep0_src, len);
    s_ep0_src += len;
    s_ep0_remaining -= len;
    USBHSD->UEP0_TX_LEN = len;
}

static void usbhs_irq_handler(void)
{
    uint8_t intflag = USBHSD->INT_FG;
    uint8_t intst = USBHSD->INT_ST;
    if (s_mode == MODE_HS)
        s_speed = (USBHSD->MIS_ST & USBHS_UDMS_HS_MOD) ? HARP_CH32_USB_SPEED_HIGH
                                                       : HARP_CH32_USB_SPEED_FULL;

    if (intflag & USBHS_UDIF_TRANSFER)
    {
        uint8_t ep = intst & USBHS_UDIS_EP_ID_MASK;
        if (!(intst & USBHS_UDIS_EP_DIR)) // SETUP/OUT
        {
            if (ep == 0)
            {
                USBHSD->UEP0_RX_CTRL &= ~USBHS_UEP_R_DONE;
                if (USBHSD->UEP0_RX_CTRL & USBHS_UEP_R_SETUP_IS)
                {
                    setup_packet_t setup;
                    memcpy(&setup, s_hs_ep0_buf, sizeof(setup));
                    if (handle_setup(&setup, s_hs_ep0_buf) == SETUP_STALL)
                    {
                        USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_STALL;
                        USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_STALL;
                    }
                    else if (setup.bmRequestType & 0x80) // IN request
                    {
                        uint16_t total = s_ep0_remaining;
                        usbhs_ep0_send_chunk();
                        s_ep0_zlp_pending = (s_ep0_remaining == 0)
                                            && (total == HS_EP0_SIZE)
                                            && (total < setup.wLength);
                        USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_ACK;
                    }
                    else if (s_ep0_out_data_pending)
                    {
                        USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_ACK;
                    }
                    else // No-data request: send status.
                    {
                        USBHSD->UEP0_TX_LEN = 0;
                        USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_ACK;
                    }
                }
                else
                {
                    USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_RES_NAK;
                    if (s_ep0_out_data_pending)
                    {
                        s_ep0_out_data_pending = false;
                        handle_ep0_out_data(s_hs_ep0_buf, USBHSD->UEP0_RX_LEN);
                        USBHSD->UEP0_TX_LEN = 0;
                        USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_ACK;
                    }
                }
            }
            else if (ep == 2)
            {
                USBHSD->UEP2_RX_CTRL &= ~USBHS_UEP_R_DONE;
                if (USBHSD->UEP2_RX_CTRL & USBHS_UEP_R_TOG_MATCH)
                {
                    rx_complete(USBHSD->UEP2_RX_LEN);
                    if (s_rx_hw_count)
                    {
                        USBHSD->UEP2_RX_DMA = (uint32_t)s_rx_buf[s_rx_hw_queue[s_rx_hw_head]];
                        USBHSD->UEP2_RX_CTRL = (USBHSD->UEP2_RX_CTRL & ~USBHS_UEP_R_RES_MASK)
                                               | USBHS_UEP_R_RES_ACK;
                    }
                    else // No free buffers: NAK until the app reads data.
                        USBHSD->UEP2_RX_CTRL = (USBHSD->UEP2_RX_CTRL & ~USBHS_UEP_R_RES_MASK)
                                               | USBHS_UEP_R_RES_NAK;
                }
            }
        }
        else // IN
        {
            if (ep == 0)
            {
                USBHSD->UEP0_TX_CTRL &= ~USBHS_UEP_T_DONE;
                if (s_set_address_pending)
                {
                    USBHSD->DEV_AD = s_set_address_value;
                    s_set_address_pending = false;
                }
                if (s_ep0_remaining || s_ep0_zlp_pending)
                {
                    s_ep0_zlp_pending = false;
                    usbhs_ep0_send_chunk();
                    USBHSD->UEP0_TX_CTRL ^= USBHS_UEP_T_TOG_DATA1;
                    USBHSD->UEP0_TX_CTRL = (USBHSD->UEP0_TX_CTRL & ~USBHS_UEP_T_RES_MASK)
                                           | USBHS_UEP_T_RES_ACK;
                }
                else
                {
                    USBHSD->UEP0_TX_CTRL = (USBHSD->UEP0_TX_CTRL & ~USBHS_UEP_T_RES_MASK)
                                           | USBHS_UEP_T_RES_NAK;
                    // Ready for the status stage of IN requests.
                    USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_ACK;
                }
            }
            else if (ep == 1)
            {
                USBHSD->UEP1_TX_CTRL = (USBHSD->UEP1_TX_CTRL & ~(USBHS_UEP_T_DONE | USBHS_UEP_T_RES_MASK))
                                       | USBHS_UEP_T_RES_NAK;
            }
            else if (ep == 2)
            {
                USBHSD->UEP2_TX_CTRL = (USBHSD->UEP2_TX_CTRL & ~(USBHS_UEP_T_DONE | USBHS_UEP_T_RES_MASK))
                                       | USBHS_UEP_T_RES_NAK;
                s_tx_busy = false;
                tx_start();
            }
        }
    }
    else if (intflag & USBHS_UDIF_BUS_RST)
    {
        USBHSD->DEV_AD = 0;
        usbhs_endp_init();
        reset_cdc_state();
        s_mode = MODE_HS;
        USBHSD->INT_FG = USBHS_UDIF_BUS_RST;
        if ((s_enum_state == ENUM_U3_INIT_FIRST) || (s_enum_state == ENUM_U2U3_SUCCESS))
        {
            // Give SuperSpeed a second chance (i.e: USB3 host that fell back
            // to USB2 on the first attempt).
            s_enum_state = ENUM_U3_INIT_SECOND;
            usb_timer_start(true);
            usbss_device_init(true); // Stays in USB2 mode until USB3 succeeds.
        }
    }
    else
    {
        USBHSD->INT_FG = intflag;
    }
}

void USBHS_IRQHandler(void) HARP_CH32_INTERRUPT;
void USBHS_IRQHandler(void)
{
    usbhs_irq_handler();
}

/*---------------------------------------------------------------------------*/
/* USB3 -> USB2 fallback timer (TIM12, 500ms period)                         */
/*---------------------------------------------------------------------------*/
static void usb_timer_init(void)
{
    TIM9_12_TimeBaseInitTypeDef tim_init = {0};
    RCC_HB2PeriphClockCmd(HARP_CH32_USB_TIMER_TIM_RCC, ENABLE);
    tim_init.TIM_Period = 5000 - 1;
    tim_init.TIM_Prescaler = (uint16_t)(harp_ch32_timer_clk_hz() / 10000 - 1);
    tim_init.TIM_ClockDivision = TIM_CKD_DIV1;
    tim_init.TIM_CounterMode = TIM_CounterMode_Up;
    TIM9_12_TimeBaseInit(HARP_CH32_USB_TIMER_TIM, &tim_init);
    TIM_ClearITPendingBit(HARP_CH32_USB_TIMER_TIM, TIM_IT_Update);
    NVIC_SetPriority(HARP_CH32_USB_TIMER_TIM_IRQn, 0);
}

static void usb_timer_start(bool enable)
{
    if (enable)
    {
        HARP_CH32_USB_TIMER_TIM->CNT = 0;
        HARP_CH32_USB_TIMER_TIM->INTFR = (uint16_t)~TIM_IT_Update;
        NVIC_EnableIRQ(HARP_CH32_USB_TIMER_TIM_IRQn);
        HARP_CH32_USB_TIMER_TIM->DMAINTENR |= TIM_IT_Update;
        HARP_CH32_USB_TIMER_TIM->CTLR1 |= TIM_CEN;
    }
    else
    {
        NVIC_DisableIRQ(HARP_CH32_USB_TIMER_TIM_IRQn);
        HARP_CH32_USB_TIMER_TIM->DMAINTENR &= ~TIM_IT_Update;
        HARP_CH32_USB_TIMER_TIM->CTLR1 &= ~TIM_CEN;
    }
}

static void fall_back_to_usb2(void)
{
    usbss_device_init(false);
    usbhs_device_init(true);
    usb_timer_start(false);
}

void TIM12_IRQHandler(void) HARP_CH32_INTERRUPT;
void TIM12_IRQHandler(void)
{
    static uint8_t u3_first_count = 0;
    if (TIM_GetITStatus(HARP_CH32_USB_TIMER_TIM, TIM_IT_Update) == SET)
    {
        TIM_ClearITPendingBit(HARP_CH32_USB_TIMER_TIM, TIM_IT_Update);
        if (s_enum_state == ENUM_U3_INIT_FIRST)
        {
            if (++u3_first_count > 2)
            {
                u3_first_count = 0;
                fall_back_to_usb2();
            }
        }
        else if (s_enum_state == ENUM_U2_INIT)
        {
            fall_back_to_usb2();
        }
    }
}

/*---------------------------------------------------------------------------*/
/* Public API                                                                */
/*---------------------------------------------------------------------------*/
void harp_ch32_usb_init(void)
{
    s_chip_rev = (DBGMCU_GetCHIPID() >> 4) & 0x0F;
    harp_ch32_timebase_init(); // Used for short delays.
    reset_cdc_state();
    s_enum_state = ENUM_UNINIT;
    usb_timer_init();
    usbss_device_init(true);
}

void harp_ch32_usb_task(void)
{
    uint32_t state = irq_save();
    tx_start();
    irq_restore(state);
}

uint32_t harp_ch32_cdc_available(void)
{
    uint32_t total = 0;
    uint32_t state = irq_save();
    for (uint8_t i = 0; i < s_rx_ready_count; ++i)
    {
        uint8_t buf = s_rx_ready_queue[(s_rx_ready_head + i) % RX_NUM_BUFS];
        total += s_rx_len[buf] - s_rx_pos[buf];
    }
    irq_restore(state);
    return total;
}

uint32_t harp_ch32_cdc_read(void* buffer, uint32_t bufsize)
{
    uint8_t* dst = (uint8_t*)buffer;
    uint32_t total = 0;
    uint32_t state = irq_save();
    while ((total < bufsize) && s_rx_ready_count)
    {
        uint8_t buf = s_rx_ready_queue[s_rx_ready_head];
        uint32_t avail = s_rx_len[buf] - s_rx_pos[buf];
        uint32_t n = (bufsize - total < avail) ? (bufsize - total) : avail;
        memcpy(dst + total, &s_rx_buf[buf][s_rx_pos[buf]], n);
        s_rx_pos[buf] += n;
        total += n;
        if (s_rx_pos[buf] >= s_rx_len[buf])
        {
            s_rx_ready_head = (s_rx_ready_head + 1) % RX_NUM_BUFS;
            --s_rx_ready_count;
            if (s_configured)
                rx_queue_buffer(buf);
        }
    }
    irq_restore(state);
    return total;
}

bool harp_ch32_cdc_connected(void)
{
    return s_configured && s_dtr;
}

uint32_t harp_ch32_cdc_write_available(void)
{
    return HARP_CH32_CDC_TX_BUFSIZE - (s_tx_head - s_tx_tail);
}

uint32_t harp_ch32_cdc_write(const void* buffer, uint32_t bufsize)
{
    const uint8_t* src = (const uint8_t*)buffer;
    if (!s_configured)
        return 0;
    uint32_t state = irq_save();
    uint32_t space = HARP_CH32_CDC_TX_BUFSIZE - (s_tx_head - s_tx_tail);
    uint32_t n = (bufsize < space) ? bufsize : space;
    for (uint32_t i = 0; i < n; ++i)
        s_tx_ring[(s_tx_head + i) & (HARP_CH32_CDC_TX_BUFSIZE - 1)] = src[i];
    s_tx_head += n;
    irq_restore(state);
    return n;
}

uint32_t harp_ch32_cdc_write_char(char ch)
{
    return harp_ch32_cdc_write(&ch, 1);
}

uint32_t harp_ch32_cdc_write_flush(void)
{
    uint32_t state = irq_save();
    tx_start();
    uint32_t pending = s_tx_head - s_tx_tail;
    irq_restore(state);
    return pending;
}

harp_ch32_usb_speed_t harp_ch32_usb_speed(void)
{
    return s_configured ? s_speed : HARP_CH32_USB_SPEED_NONE;
}
