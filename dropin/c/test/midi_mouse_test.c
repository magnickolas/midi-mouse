// midi_mouse.h: the byte stream split and joined anywhere, other MIDI traffic mixed in, and the
// protocol's own examples (docs/protocol.md). Builds as C and as C++:
//   cc  -std=c99   -Wall -Wextra -Werror dropin/c/test/midi_mouse_test.c
//   c++ -x c++     -Wall -Wextra -Werror dropin/c/test/midi_mouse_test.c
#include "../midi_mouse.h"

#include <stdio.h>

static int failures = 0;
#define EXPECT(x)                                                         \
  do {                                                                    \
    if (!(x)) {                                                           \
      fprintf(stderr, "%s:%d: FAILED: %s\n", __FILE__, __LINE__, #x);     \
      failures++;                                                         \
    }                                                                     \
  } while (0)

typedef struct {
  midi_mouse_event e[16];
  int n;
} events;

static void collect(const midi_mouse_event *event, void *context) {
  events *list = (events *)context;
  if (list->n < 16) list->e[list->n] = *event;
  list->n++;
}

// Writes one message into out (11 bytes).
static void message(uint8_t *out, uint8_t seq, uint8_t kind, int a, int b) {
  a += 8192;
  b += 8192;
  const uint8_t m[11] = {0xF0, 0x7D, 0x48, 0x4D, seq, kind, (uint8_t)(a & 0x7F), (uint8_t)(a >> 7),
                         (uint8_t)(b & 0x7F), (uint8_t)(b >> 7), 0xF7};
  for (int i = 0; i < 11; i++) out[i] = m[i];
}

static int is_motion(const midi_mouse_event *e, int dx, int dy) {
  return e->kind == MIDI_MOUSE_MOTION && e->a == dx && e->b == dy;
}
static int is_button(const midi_mouse_event *e, int button, int down) {
  return e->kind == MIDI_MOUSE_BUTTON && e->button == button && e->down == down;
}
static int is_scroll(const midi_mouse_event *e, int x, int y) {
  return e->kind == MIDI_MOUSE_SCROLL && e->a == x && e->b == y;
}

static void split_and_joined(void) {
  uint8_t s[44];
  message(s, 0, 0, -300, 7);
  const uint8_t down[11] = {0xF0, 0x7D, 0x48, 0x4D, 1, 1, 1, 1, 0, 0, 0xF7};
  const uint8_t up[11] = {0xF0, 0x7D, 0x48, 0x4D, 2, 1, 1, 0, 0, 0, 0xF7};
  for (int i = 0; i < 11; i++) s[11 + i] = down[i], s[22 + i] = up[i];
  message(s + 33, 3, 2, 0, -2);
  midi_mouse_parser p;
  midi_mouse_init(&p);
  events got = {{{MIDI_MOUSE_MOTION, 0, 0, 0, 0}}, 0};
  // In pieces that cut messages in two, with a real-time byte inside one.
  const uint8_t clock = 0xF8;
  midi_mouse_feed(&p, s, 5, collect, &got);
  midi_mouse_feed(&p, &clock, 1, collect, &got);
  midi_mouse_feed(&p, s + 5, 25, collect, &got);
  midi_mouse_feed(&p, s + 30, sizeof s - 30, collect, &got);
  EXPECT(got.n == 4);
  if (got.n == 4) {
    EXPECT(is_motion(&got.e[0], -300, 7));
    EXPECT(is_button(&got.e[1], 1, 1));
    EXPECT(is_button(&got.e[2], 1, 0));
    EXPECT(is_scroll(&got.e[3], 0, -2));
  }
  EXPECT(p.lost == 0);
}

static void gap_and_foreign_traffic(void) {
  midi_mouse_parser p;
  midi_mouse_init(&p);
  events got = {{{MIDI_MOUSE_MOTION, 0, 0, 0, 0}}, 0};
  uint8_t m[11];
  message(m, 126, 0, 1, 1);
  midi_mouse_feed(&p, m, 11, collect, &got);
  // Someone else's System Exclusive, and a note.
  const uint8_t other[9] = {0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7, 0x90, 60, 100};
  midi_mouse_feed(&p, other, sizeof other, collect, &got);
  // 127 and 0 never arrive.
  message(m, 1, 0, 2, 2);
  midi_mouse_feed(&p, m, 11, collect, &got);
  EXPECT(got.n == 2);
  EXPECT(p.lost == 2);
}

static void cut_short_too_long_and_unknown(void) {
  midi_mouse_parser p;
  midi_mouse_init(&p);
  events got = {{{MIDI_MOUSE_MOTION, 0, 0, 0, 0}}, 0};
  const uint8_t s[] = {0xF0, 0x7D, 0x48, 0x4D, 0, 0, 0x00,                       // cut short by F0
                       0xF0, 0x7D, 0x48, 0x4D, 1, 0, 0, 0x40, 0, 0x40, 0, 0xF7,  // a byte too many
                       0xF0, 0x7D, 0x48, 0x4D, 2, 9, 0, 0x40, 0, 0x40, 0xF7};    // unknown kind
  midi_mouse_feed(&p, s, sizeof s, collect, &got);
  uint8_t m[11];
  message(m, 3, 0, 5, -5);
  midi_mouse_feed(&p, m, 11, collect, &got);
  EXPECT(got.n == 1);
  if (got.n == 1) EXPECT(is_motion(&got.e[0], 5, -5));
}

static void protocol_examples(void) {
  midi_mouse_parser p;
  midi_mouse_init(&p);
  events got = {{{MIDI_MOUSE_MOTION, 0, 0, 0, 0}}, 0};
  const uint8_t s[] = {0xF0, 0x7D, 0x48, 0x4D, 0x05, 0x00, 0x54, 0x3D, 0x07, 0x40, 0xF7,
                       0xF0, 0x7D, 0x48, 0x4D, 0x7F, 0x01, 0x01, 0x01, 0x00, 0x00, 0xF7,
                       0xF0, 0x7D, 0x48, 0x4D, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0xF7,
                       0xF0, 0x7D, 0x48, 0x4D, 0x01, 0x02, 0x00, 0x40, 0x01, 0x40, 0xF7};
  midi_mouse_feed(&p, s, sizeof s, collect, &got);
  EXPECT(got.n == 4);
  if (got.n == 4) {
    EXPECT(is_motion(&got.e[0], -300, 7));
    EXPECT(is_button(&got.e[1], 1, 1));
    EXPECT(is_button(&got.e[2], 1, 0));
    EXPECT(is_scroll(&got.e[3], 0, 1));
  }
  EXPECT(p.lost == 121); // 5, then 127: 6..126 skipped
  // Value edges: 7F 3F is -1, 01 40 is +1, 00 00 is -8192, 7F 7F is 8191.
  midi_mouse_init(&p);
  got.n = 0;
  const uint8_t edges[] = {0xF0, 0x7D, 0x48, 0x4D, 0, 0, 0x7F, 0x3F, 0x01, 0x40, 0xF7,
                           0xF0, 0x7D, 0x48, 0x4D, 1, 0, 0x00, 0x00, 0x7F, 0x7F, 0xF7};
  midi_mouse_feed(&p, edges, sizeof edges, collect, &got);
  EXPECT(got.n == 2);
  if (got.n == 2) {
    EXPECT(is_motion(&got.e[0], -1, 1));
    EXPECT(is_motion(&got.e[1], -8192, 8191));
  }
}

int main(void) {
  split_and_joined();
  gap_and_foreign_traffic();
  cut_short_too_long_and_unknown();
  protocol_examples();
  if (failures) return 1;
  printf("midi_mouse.h: ok\n");
  return 0;
}
