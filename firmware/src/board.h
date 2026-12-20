// The wiring of the boards this firmware runs on, chosen by the SDK's board (-DPICO_BOARD=...).
#ifndef BOARD_H_
#define BOARD_H_

#if defined(ADAFRUIT_FEATHER_RP2040_USB_HOST)
// Adafruit Feather RP2040 with USB Type A Host (its schematic).
#define HOST_DP_PIN 16 // D- is the next pin
#define HOST_5V_PIN 18 // high switches the boost converter that feeds the A socket
#define LED_PIN 13     // red
#elif defined(WAVESHARE_RP2350_USB_A)
// Waveshare RP2350-USB-A (the SDK's board header). The A socket is fed straight from USB-C.
#define HOST_DP_PIN 12 // D- is the next pin
#define RGB_LED_PIN 16 // WS2812
#else
#error "No wiring for this board: add it to board.h"
#endif

#endif
