// A USB mouse in, MIDI mouse messages out (../../docs/protocol.md). The boards it runs on: board.h.
//
// Core 1 is the USB host: PIO bit-bangs the A socket, TinyUSB reads the mouse's reports, and each
// report becomes events in a queue. Core 0 is the USB MIDI device the phone sees and sends every
// event as one System Exclusive message. Neither core sleeps, so an event waits only for the
// phone's next IN token.
#include <string.h>

#include "hardware/clocks.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pio_usb.h"
#include "host/hcd.h"
#include "tusb.h"

#include "board.h"
#include "mouse_hid.h"
#ifdef RGB_LED_PIN
#include "hardware/pio.h"
#include "ws2812.pio.h"
#endif

// ---- diagnostics (-DADAPTER_DEBUG=1) ----------------------------------------------------------
// Both USB ports are taken, so what the host side sees goes out the MIDI port: one System
// Exclusive `F0 7D 48 44 tag nibbles... F7` per record (tools: listen with any MIDI monitor).
#if ADAPTER_DEBUG
// The log is kept from the start and sent again from its first record whenever the host sends
// anything, so a listener that opens the port late still sees how the mouse came up.
#define DBG_LOG 6000u
static uint8_t dbg_log[DBG_LOG];
static volatile uint32_t dbg_head;
static uint32_t dbg_sent;
// Core 1 only. Once the log is full, later records are dropped.
static void dbg(char tag, const uint8_t *data, size_t length) {
  if (length > 200) length = 200;
  uint32_t at = dbg_head;
  if (at + length + 2 > DBG_LOG) return;
  dbg_log[at++] = (uint8_t)tag;
  dbg_log[at++] = (uint8_t)length;
  for (size_t i = 0; i < length; i++) dbg_log[at++] = data[i];
  __atomic_store_n(&dbg_head, at, __ATOMIC_RELEASE);
}
// Core 0.
static void dbg_send(void) {
  if (!tud_midi_mounted() || dbg_sent == __atomic_load_n(&dbg_head, __ATOMIC_ACQUIRE)) return;
  uint8_t out[5 + 400 + 1] = {0xF0, 0x7D, 0x48, 0x44, dbg_log[dbg_sent] & 0x7F};
  uint8_t length = dbg_log[dbg_sent + 1];
  size_t n = 5;
  for (size_t i = 0; i < length; i++) {
    uint8_t b = dbg_log[dbg_sent + 2 + i];
    out[n++] = b >> 4;
    out[n++] = b & 0x0F;
  }
  out[n++] = 0xF7;
  dbg_sent += 2u + length;
  size_t sent = 0;
  uint64_t give_up = time_us_64() + 200000;
  while (sent < n && time_us_64() < give_up) {
    sent += tud_midi_stream_write(0, out + sent, (uint32_t)(n - sent));
    tud_task();
  }
}
static volatile uint32_t dbg_loops; // core 1's main loop
static volatile uint32_t dbg_events; // host events seen
// Core 0's own beat, not through the log: `F0 7D 48 43 ...`, 7 bits a byte.
static void dbg_beat(void) {
  static uint64_t next;
  static uint8_t n;
  if (!tud_midi_mounted() || time_us_64() < next) return;
  next = time_us_64() + 1000000;
  uint32_t loops = dbg_loops, head = dbg_head, events = dbg_events;
  const uint8_t out[] = {0xF0, 0x7D, 0x48, 0x43, n++ & 0x7F,
                         loops & 0x7F, loops >> 7 & 0x7F, loops >> 14 & 0x7F, loops >> 21 & 0x7F,
                         head & 0x7F, head >> 7 & 0x7F, dbg_sent & 0x7F, dbg_sent >> 7 & 0x7F,
                         events & 0x7F, events >> 7 & 0x7F, 0xF7};
  tud_midi_stream_write(0, out, sizeof out);
}
#define DBG(tag, ...) do { const uint8_t d_[] = {__VA_ARGS__}; dbg(tag, d_, sizeof d_); } while (0)
#else
#define dbg(tag, data, length) ((void)0)
#define dbg_send() ((void)0)
#define dbg_beat() ((void)0)
#define DBG(tag, ...) ((void)0)
#endif

// ---- status light -----------------------------------------------------------------------------
// Fast blink: the host has not taken the adapter, or put it to sleep. Slow blink: taken, no mouse
// recognised yet. Lit: working. A colour LED also says it in red, amber and green.
#ifdef RGB_LED_PIN
// PIO USB has the first two PIO blocks.
#define LED_PIO pio2
static void led_init(void) {
  uint offset = pio_add_program(LED_PIO, &ws2812_program);
  pio_gpio_init(LED_PIO, RGB_LED_PIN);
  pio_sm_set_consecutive_pindirs(LED_PIO, 0, RGB_LED_PIN, 1, true);
  pio_sm_config config = ws2812_program_get_default_config(offset);
  sm_config_set_sideset_pins(&config, RGB_LED_PIN);
  sm_config_set_out_shift(&config, false, true, 24);
  sm_config_set_fifo_join(&config, PIO_FIFO_JOIN_TX);
  sm_config_set_clkdiv(&config, (float)clock_get_hz(clk_sys) / (800000 * 10));
  pio_sm_init(LED_PIO, 0, offset, &config);
  pio_sm_set_enabled(LED_PIO, 0, true);
}
// Green, red, blue from the top byte down; dim, it sits beside a screen.
static void led_put(uint32_t colour) {
  static uint32_t shown = UINT32_MAX;
  if (colour == shown) return;
  shown = colour;
  pio_sm_put(LED_PIO, 0, colour << 8);
}
static void led_show(bool ready, bool mouse, uint64_t now) {
  if (!ready) {
    led_put(now >> 17 & 1 ? 0x001000 : 0);
  } else if (!mouse) {
    led_put(now >> 19 & 1 ? 0x0a1000 : 0);
  } else {
    led_put(0x100000);
  }
}
#else
static void led_init(void) {
  gpio_init(LED_PIN);
  gpio_set_dir(LED_PIN, GPIO_OUT);
}
static void led_show(bool ready, bool mouse, uint64_t now) {
  gpio_put(LED_PIN, !ready ? (now >> 17 & 1) : mouse ? 1 : (now >> 19 & 1));
}
#endif

#if ADAPTER_DEBUG
// Whether the A socket is fed: always, where the board has no switch for it.
static uint8_t host_5v(void) {
#ifdef HOST_5V_PIN
  return (uint8_t)gpio_get_out_level(HOST_5V_PIN);
#else
  return 1;
#endif
}
#endif

// ---- between the cores ------------------------------------------------------------------------

// One writer (core 1), one reader (core 0); each owns its index.
#define RING 256u
static mouse_event_t ring[RING];
static volatile uint32_t ring_head, ring_tail;
static volatile uint8_t mice;

static void push(const mouse_event_t *events, size_t count) {
  for (size_t i = 0; i < count; i++) {
    // Core 0 always empties the queue, to the phone or to nowhere: wait, and lose nothing.
    while (ring_head - ring_tail == RING) tight_loop_contents();
    ring[ring_head % RING] = events[i];
    __atomic_store_n(&ring_head, ring_head + 1, __ATOMIC_RELEASE);
  }
}

// ---- core 1: the mouse ------------------------------------------------------------------------

typedef struct {
  uint8_t dev_addr, idx;
  bool used;
  mouse_iface_t mouse;
} slot_t;
static slot_t slots[CFG_TUH_HID];

static slot_t *slot(uint8_t dev_addr, uint8_t idx) {
  for (size_t i = 0; i < CFG_TUH_HID; i++) {
    if (slots[i].used && slots[i].dev_addr == dev_addr && slots[i].idx == idx) return &slots[i];
  }
  return NULL;
}

void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t idx, const uint8_t *descriptor, uint16_t length) {
  slot_t *free = NULL;
  for (size_t i = 0; i < CFG_TUH_HID && !free; i++) {
    if (!slots[i].used) free = &slots[i];
  }
  DBG('H', dev_addr, idx, tuh_hid_interface_protocol(dev_addr, idx), tuh_hid_get_protocol(dev_addr, idx),
      (uint8_t)(length >> 8), (uint8_t)length, descriptor != NULL, free != NULL);
#if ADAPTER_DEBUG
  for (uint16_t at = 0; descriptor && at < length; at += 48) {
    dbg('D', descriptor + at, (size_t)(length - at > 48 ? 48 : length - at));
  }
#endif
  if (!free) return;
  if (descriptor && length && mouse_parse(&free->mouse, descriptor, length)) {
    DBG('P', free->mouse.layouts, free->mouse.report_ids, free->mouse.layout[0].report_id,
        (uint8_t)free->mouse.layout[0].x.offset, free->mouse.layout[0].x.size,
        (uint8_t)free->mouse.layout[0].y.offset, free->mouse.layout[0].y.size,
        (uint8_t)free->mouse.layout[0].wheel.offset, free->mouse.layout[0].wheel.size,
        free->mouse.layout[0].buttons);
    // The mouse's own report: every button, the full width of its motion.
  } else if (tuh_hid_interface_protocol(dev_addr, idx) == HID_ITF_PROTOCOL_MOUSE) {
    // A descriptor too long to read, or one this parser makes nothing of.
    if (tuh_hid_get_protocol(dev_addr, idx) != HID_PROTOCOL_BOOT) {
      tuh_hid_set_protocol(dev_addr, idx, HID_PROTOCOL_BOOT);
    }
    mouse_boot(&free->mouse);
  } else {
    // A keyboard or media-key interface: never polled, so it costs the bus nothing.
    DBG('N', dev_addr, idx);
    return;
  }
  free->dev_addr = dev_addr;
  free->idx = idx;
  free->used = true;
  mice = (uint8_t)(mice + 1);
  bool polling = tuh_hid_receive_report(dev_addr, idx);
  DBG('S', dev_addr, idx, polling);
  (void)polling;
}

void tuh_hid_set_protocol_complete_cb(uint8_t dev_addr, uint8_t idx, uint8_t protocol) {
  (void)protocol;
  if (slot(dev_addr, idx)) tuh_hid_receive_report(dev_addr, idx);
}

void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t idx) {
  slot_t *s = slot(dev_addr, idx);
  if (!s) return;
  mouse_event_t events[MOUSE_MAX_EVENTS];
  push(events, mouse_release(&s->mouse, events));
  s->used = false;
  mice = (uint8_t)(mice - 1);
}

void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t idx, const uint8_t *report, uint16_t length) {
  slot_t *s = slot(dev_addr, idx);
  if (!s) return;
  mouse_event_t events[MOUSE_MAX_EVENTS];
  size_t count = mouse_decode(&s->mouse, report, length, events);
#if ADAPTER_DEBUG
  static uint8_t shown;
  if (shown < 24) {
    shown++;
    dbg('R', report, length);
    DBG('E', dev_addr, idx, (uint8_t)count);
  }
#endif
  push(events, count);
  tuh_hid_receive_report(dev_addr, idx);
}

// Devices the host has set up, whatever they are.
static uint8_t devices;

void tuh_mount_cb(uint8_t dev_addr) {
  (void)dev_addr;
  devices = (uint8_t)(devices + 1);
#if ADAPTER_DEBUG
  uint16_t vid = 0, pid = 0;
  tuh_vid_pid_get(dev_addr, &vid, &pid);
  DBG('M', dev_addr, (uint8_t)(vid >> 8), (uint8_t)vid, (uint8_t)(pid >> 8), (uint8_t)pid);
#endif
}
void tuh_umount_cb(uint8_t dev_addr) {
  (void)dev_addr;
  if (devices) devices = (uint8_t)(devices - 1);
  DBG('U', dev_addr);
}

// TinyUSB gives up on a device after three failed tries and waits for it to be plugged in again.
// On a phone's supply a mouse can need longer than that to answer: while something sits on the
// socket and nothing is set up, start over every few seconds.
static void retry_enumeration(void) {
  static uint64_t since;
  uint64_t now = time_us_64();
  if (devices || !hcd_port_connect_status(BOARD_TUH_RHPORT)) {
    since = now;
  } else if (now - since > 3000000) {
    since = now;
    DBG('A', devices);
    hcd_event_device_attach(BOARD_TUH_RHPORT, false);
  }
}

#if ADAPTER_DEBUG
// Every host event (attach, remove, transfer done, a deferred call), the first 80 of them.
void tuh_event_hook_cb(uint8_t rhport, uint32_t eventid, bool in_isr) {
  uint32_t n = dbg_events;
  dbg_events = n + 1;
  if (n < 80 && !in_isr) DBG('V', rhport, (uint8_t)eventid);
}
#endif

static void host_core(void) {
  // PIO USB's 1 ms frame timer runs on the core that starts it: this one, away from the device.
  pio_usb_configuration_t pio = PIO_USB_DEFAULT_CONFIG;
  pio.pin_dp = HOST_DP_PIN;
  tuh_configure(BOARD_TUH_RHPORT, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &pio);
  tuh_hid_set_default_protocol(HID_PROTOCOL_REPORT);
  tusb_rhport_init_t host = {.role = TUSB_ROLE_HOST, .speed = TUSB_SPEED_AUTO};
  bool up = tusb_init(BOARD_TUH_RHPORT, &host);
  (void)up;
#if ADAPTER_DEBUG
  uint64_t beat = 0;
  uint8_t beats = 0;
  while (true) {
    tuh_task();
    retry_enumeration();
    dbg_loops = dbg_loops + 1;
    if (time_us_64() > beat) {
      beat = time_us_64() + 5000000;
      DBG('B', beats++, up, mice, tud_mounted(), tud_suspended(), (uint8_t)gpio_get(HOST_DP_PIN),
          (uint8_t)gpio_get(HOST_DP_PIN + 1), host_5v());
    }
  }
#else
  while (true) {
    tuh_task();
    retry_enumeration();
  }
#endif
}

// ---- core 0: the phone ------------------------------------------------------------------------

// How long the phone may leave the endpoint unread before the motion that waits is thrown away:
// by then it is old input, and the game counts the gap in the sequence numbers. Buttons and
// scrolls are kept, however late: a release that never arrives leaves the button held.
#define STALE_US 20000

static bool pop(mouse_event_t *event) {
  if (ring_tail == __atomic_load_n(&ring_head, __ATOMIC_ACQUIRE)) return false;
  *event = ring[ring_tail % RING];
  ring_tail = ring_tail + 1;
  return true;
}

// Motion that queued up behind a full endpoint goes out as one move. Buttons and scrolls are
// never merged and never pass each other.
static void merge_motion(mouse_event_t *held) {
  while (ring_tail != __atomic_load_n(&ring_head, __ATOMIC_ACQUIRE)) {
    const mouse_event_t *next = &ring[ring_tail % RING];
    int32_t a = held->a + next->a, b = held->b + next->b;
    if (next->kind != MOUSE_MOTION || a > MOUSE_VALUE_MAX || a < MOUSE_VALUE_MIN ||
        b > MOUSE_VALUE_MAX || b < MOUSE_VALUE_MIN) {
      return;
    }
    held->a = (int16_t)a;
    held->b = (int16_t)b;
    ring_tail = ring_tail + 1;
  }
}

// Throws away the motion that waits and keeps the rest in its order. Only the events between the
// tail and the head as it is now are touched, and core 1 writes at the head or after it.
static bool drop_motion(void) {
  uint32_t keep = __atomic_load_n(&ring_head, __ATOMIC_ACQUIRE);
  for (uint32_t at = keep; at != ring_tail;) {
    at--;
    if (ring[at % RING].kind != MOUSE_MOTION) {
      keep--;
      ring[keep % RING] = ring[at % RING];
    }
  }
  bool dropped = keep != ring_tail;
  ring_tail = keep;
  return dropped;
}

static void bridge(void) {
  static mouse_event_t held;
  static bool holding;
  static uint8_t packets[16], sent = 4, seq;
  static uint64_t waiting_since;
  static bool skipped; // the sequence number already shows that something is missing

  if (!tud_midi_mounted() || tud_suspended()) {
    // Nobody listens. A message cut short is no message: the game's parser starts over at F0.
    mouse_event_t drop;
    bool moved = false;
    while (pop(&drop)) moved = true;
    // The host put the idle adapter to sleep: the mouse wakes it, if the host lets it.
    static uint64_t woke;
    if (moved && tud_suspended() && time_us_64() - woke > 100000) {
      woke = time_us_64();
      tud_remote_wakeup();
    }
    holding = false;
    sent = 4;
    waiting_since = 0;
    return;
  }

  while (true) {
    if (sent == 4) {
      if (!holding && !pop(&held)) return;
      holding = true;
      if (waiting_since && held.kind == MOUSE_MOTION) merge_motion(&held);
      mouse_packets(&held, seq, packets);
      sent = 0;
    }
    // A packet goes in whole or not at all.
    while (sent < 4 && tud_midi_packet_write(&packets[4 * sent])) sent++;
    if (sent == 4) {
      holding = false;
      seq = (seq + 1) & 0x7F;
      waiting_since = 0;
      skipped = false;
      continue;
    }
    uint64_t now = time_us_64();
    if (!waiting_since) waiting_since = now;
    if (sent == 0) {
      // Nothing of this event is out yet: next time it is encoded again, with what joined it.
      sent = 4;
      if (now - waiting_since > STALE_US) {
        bool dropped = drop_motion();
        if (held.kind == MOUSE_MOTION) {
          holding = false;
          dropped = true;
        }
        if (dropped && !skipped) {
          seq = (seq + 1) & 0x7F; // the game sees that something is missing
          skipped = true;
        }
      }
    }
    return;
  }
}

int main(void) {
  // PIO USB needs a system clock that divides to 48 MHz.
  set_sys_clock_khz(120000, true);

#ifdef HOST_5V_PIN
  // The mouse is fed first and the phone told about the adapter after: a mouse switched on later
  // pulls the supply down far enough to restart the board, which a phone's port then repeats
  // without end.
  gpio_init(HOST_5V_PIN);
  gpio_set_dir(HOST_5V_PIN, GPIO_OUT);
  // The socket's 5 V comes from a boost converter. Switched on in one go, it and the mouse behind
  // it take a gulp of current that a phone's port answers by dropping the supply; switched on in
  // lengthening pulses over half a second, the mouse's capacitors fill a little at a time.
  for (uint32_t step = 0; step < 250; step++) {
    uint32_t on = 50 + step * 8; // of a 2 ms period
    gpio_put(HOST_5V_PIN, 1);
    busy_wait_us(on);
    if (on < 2000) {
      gpio_put(HOST_5V_PIN, 0);
      busy_wait_us(2000 - on);
    }
  }
  gpio_put(HOST_5V_PIN, 1);
#endif
  // The mouse settles on the supply before the phone is told about the adapter.
  sleep_ms(300);
  led_init();

  tusb_rhport_init_t device = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_AUTO};
  tusb_init(BOARD_TUD_RHPORT, &device);
  multicore_launch_core1(host_core);

  while (true) {
    tud_task();
    // What the phone sends is not read, but must not fill the endpoint.
    uint8_t in[4];
    while (tud_midi_available() && tud_midi_packet_read(in)) {
#if ADAPTER_DEBUG
      dbg_sent = 0;
#endif
    }
    bridge();
    dbg_send();
    dbg_beat();
    led_show(tud_mounted() && !tud_suspended(), mice, time_us_64());
  }
}
