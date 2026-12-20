// A USB mouse's reports as ordered events, and those events as MIDI mouse messages
// (../../docs/protocol.md). No hardware in here: test/test_mouse_hid.c
// runs it on a computer.
#ifndef MOUSE_HID_H
#define MOUSE_HID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { MOUSE_MOTION = 0, MOUSE_BUTTON = 1, MOUSE_SCROLL = 2 };

// Motion: a = dx, b = dy, down positive. Button: a = its number (0 left, 1 right, 2 middle,
// 3 back, 4 forward), b = 1 for down. Scroll: a = across, b = wheel detents, up positive.
typedef struct {
  uint8_t kind;
  int16_t a, b;
} mouse_event_t;

// The most one event carries: the message has 14 bits a value.
#define MOUSE_VALUE_MAX 8191
#define MOUSE_VALUE_MIN (-8192)

#define MOUSE_MAX_BUTTONS 8
#define MOUSE_MAX_LAYOUTS 3
// The most events one report decodes to: split motion, every button, a scroll.
#define MOUSE_MAX_EVENTS 16

// Where a value sits in a report: its first bit and its width, 0 when the report has none.
typedef struct {
  uint16_t offset;
  uint8_t size;
} mouse_field_t;

typedef struct {
  uint8_t report_id;
  mouse_field_t x, y, wheel, pan;
  uint16_t button[MOUSE_MAX_BUTTONS];
  uint8_t buttons; // bit n: the report has button n
} mouse_layout_t;

// One HID interface of a mouse.
typedef struct {
  mouse_layout_t layout[MOUSE_MAX_LAYOUTS];
  uint8_t layouts;
  bool report_ids; // reports start with their ID
  uint8_t held;    // the buttons last reported down
} mouse_iface_t;

// Reads a report descriptor. False when it describes no report with relative X and Y.
bool mouse_parse(mouse_iface_t *mouse, const uint8_t *descriptor, size_t length);
// The boot protocol's fixed report: three buttons, 8-bit X, Y and wheel.
void mouse_boot(mouse_iface_t *mouse);
// Decodes one report into `out` (room for MOUSE_MAX_EVENTS): motion, then button changes in
// button order, then scroll. Returns how many.
size_t mouse_decode(mouse_iface_t *mouse, const uint8_t *report, size_t length, mouse_event_t *out);
// Releases what is still held (the mouse went away). Returns how many events.
size_t mouse_release(mouse_iface_t *mouse, mouse_event_t *out);
// One event as its 11-byte System Exclusive message `F0 7D 48 4D seq kind a_lo a_hi b_lo b_hi F7`,
// in the four 4-byte packets USB MIDI sends it as.
void mouse_packets(const mouse_event_t *event, uint8_t seq, uint8_t out[16]);

#endif
