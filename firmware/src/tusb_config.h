#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#define CFG_TUSB_OS OPT_OS_PICO
#define CFG_TUSB_DEBUG 0

// The native port is the MIDI device the phone sees.
#define BOARD_TUD_RHPORT 0
#define CFG_TUD_ENABLED 1
#define CFG_TUD_MAX_SPEED OPT_MODE_FULL_SPEED
#define CFG_TUD_ENDPOINT0_SIZE 64
#define CFG_TUD_MIDI 1
#define CFG_TUD_MIDI_RX_BUFSIZE 64
// Eight events; past that, motion is merged (main.c).
#define CFG_TUD_MIDI_TX_BUFSIZE 128

// The USB A socket, bit-banged by PIO, is the host the mouse plugs into.
#define BOARD_TUH_RHPORT 1
#define CFG_TUH_ENABLED 1
#define CFG_TUH_MAX_SPEED OPT_MODE_FULL_SPEED
#define CFG_TUH_RPI_PIO_USB 1
// Holds a report descriptor; a gaming mouse's runs to a few hundred bytes.
#define CFG_TUH_ENUMERATION_BUFSIZE 1024
#define CFG_TUH_HUB 1
#define CFG_TUH_DEVICE_MAX 4
#define CFG_TUH_HID 8
#define CFG_TUH_HID_EPIN_BUFSIZE 64
#define CFG_TUH_HID_EPOUT_BUFSIZE 64

#endif
