// What the phone sees: one class-compliant USB MIDI interface.
#include <string.h>

#include "pico/unique_id.h"
#include "tusb.h"

// pid.codes' test ID: fine on a desk, not for a product.
#define USB_VID 0x1209
#define USB_PID 0x0001
// The mouse is fed from this port too.
#define USB_MILLIAMPS 300

static const tusb_desc_device_t DEVICE = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

#define CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_MIDI_DESC_LEN)
static const uint8_t CONFIG[] = {
    // Remote wakeup: a host that put the idle adapter to sleep is woken by the mouse (main.c).
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, CONFIG_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, USB_MILLIAMPS),
    TUD_MIDI_DESCRIPTOR(0, 0, 0x01, 0x81, 64),
};

const uint8_t *tud_descriptor_device_cb(void) { return (const uint8_t *)&DEVICE; }

const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
  (void)index;
  return CONFIG;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
  (void)langid;
  static uint16_t out[1 + 32];
  char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
  const char *text;
  switch (index) {
    case 0: out[1] = 0x0409; out[0] = (uint16_t)((TUSB_DESC_STRING << 8) | 4); return out;
    case 1: text = "MIDI Mouse"; break;
    case 2: text = "Mouse MIDI adapter"; break;
    case 3: pico_get_unique_board_id_string(serial, sizeof serial); text = serial; break;
    default: return NULL;
  }
  size_t length = strlen(text);
  if (length > 32) length = 32;
  for (size_t i = 0; i < length; i++) out[1 + i] = (uint16_t)text[i];
  out[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * length + 2));
  return out;
}
