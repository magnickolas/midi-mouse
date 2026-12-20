// cc -Wall -Wextra -I src test/test_mouse_hid.c src/mouse_hid.c -o /tmp/test_mouse_hid && /tmp/test_mouse_hid
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "mouse_hid.h"

// A gaming mouse's report: ID 1, 5 buttons and 3 bits of padding, 16-bit X and Y, 8-bit wheel,
// 8-bit AC Pan; then a consumer-control report (ID 2) the mouse does not move with.
static const uint8_t GAMING[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x01, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95, 0x05, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x03, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x00, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x06,
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
    0x05, 0x0C, 0x0A, 0x38, 0x02, 0x95, 0x01, 0x81, 0x06,
    0xC0, 0xC0,
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02, 0x19, 0x00, 0x2A, 0x3C, 0x02,
    0x15, 0x00, 0x26, 0x3C, 0x02, 0x95, 0x01, 0x75, 0x10, 0x81, 0x00, 0xC0,
};

static void expect(mouse_event_t got, uint8_t kind, int a, int b) {
  assert(got.kind == kind && got.a == a && got.b == b);
}

int main(void) {
  mouse_iface_t mouse;
  mouse_event_t out[MOUSE_MAX_EVENTS];

  assert(mouse_parse(&mouse, GAMING, sizeof GAMING));
  assert(mouse.layouts == 1 && mouse.report_ids && mouse.layout[0].report_id == 1);

  // Left down while moving (-300, 7): the motion, then the press.
  const uint8_t press[] = {0x01, 0x01, 0xD4, 0xFE, 0x07, 0x00, 0x00, 0x00};
  assert(mouse_decode(&mouse, press, sizeof press, out) == 2);
  expect(out[0], MOUSE_MOTION, -300, 7);
  expect(out[1], MOUSE_BUTTON, 0, 1);

  // Left up and right and back down in one report, wheel down one, pan right two: in button order.
  const uint8_t chord[] = {0x01, 0x0A, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x02};
  assert(mouse_decode(&mouse, chord, sizeof chord, out) == 4);
  expect(out[0], MOUSE_BUTTON, 0, 0);
  expect(out[1], MOUSE_BUTTON, 1, 1);
  expect(out[2], MOUSE_BUTTON, 3, 1);
  expect(out[3], MOUSE_SCROLL, 2, -1);

  // The other report ID changes nothing, and neither does a report that repeats the buttons.
  const uint8_t consumer[] = {0x02, 0xE9, 0x00};
  assert(mouse_decode(&mouse, consumer, sizeof consumer, out) == 0);
  const uint8_t same[] = {0x01, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  assert(mouse_decode(&mouse, same, sizeof same, out) == 0);

  // A move past 14 bits is split, and adds up.
  const uint8_t far[] = {0x01, 0x0A, 0x30, 0x75, 0x00, 0x80, 0x00, 0x00}; // (30000, -32768)
  size_t n = mouse_decode(&mouse, far, sizeof far, out);
  int x = 0, y = 0;
  for (size_t i = 0; i < n; i++) {
    assert(out[i].kind == MOUSE_MOTION && out[i].a <= MOUSE_VALUE_MAX && out[i].b >= MOUSE_VALUE_MIN);
    x += out[i].a;
    y += out[i].b;
  }
  assert(n == 4 && x == 30000 && y == -32768);

  // Unplugged with two buttons held: both come up.
  assert(mouse_release(&mouse, out) == 2);
  expect(out[0], MOUSE_BUTTON, 1, 0);
  expect(out[1], MOUSE_BUTTON, 3, 0);

  // The boot protocol, with a 3-byte report that has no wheel.
  mouse_boot(&mouse);
  const uint8_t boot[] = {0x04, 0xFB, 0x02};
  assert(mouse_decode(&mouse, boot, sizeof boot, out) == 2);
  expect(out[0], MOUSE_MOTION, -5, 2);
  expect(out[1], MOUSE_BUTTON, 2, 1);

  // A keyboard is no mouse.
  const uint8_t keyboard[] = {0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7,
                              0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0xC0};
  assert(!mouse_parse(&mouse, keyboard, sizeof keyboard));

  // The bytes the game reads (midi_mouse.rs): F0 7D 48 4D seq kind a_lo a_hi b_lo b_hi F7.
  uint8_t packets[16];
  mouse_packets(&(mouse_event_t){MOUSE_MOTION, -300, 7}, 5, packets);
  const uint8_t motion[16] = {0x04, 0xF0, 0x7D, 0x48, 0x04, 0x4D, 0x05, 0x00,
                              0x04, 0x54, 0x3D, 0x07, 0x06, 0x40, 0xF7, 0x00};
  assert(!memcmp(packets, motion, 16));
  mouse_packets(&(mouse_event_t){MOUSE_BUTTON, 1, 1}, 127, packets);
  const uint8_t button[16] = {0x04, 0xF0, 0x7D, 0x48, 0x04, 0x4D, 0x7F, 0x01,
                              0x04, 0x01, 0x01, 0x00, 0x06, 0x00, 0xF7, 0x00};
  assert(!memcmp(packets, button, 16));

  puts("ok");
  return 0;
}
