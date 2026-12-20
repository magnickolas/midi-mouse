// midi_mouse_coremidi.c on a Mac, without hardware: listening starts first, then a virtual MIDI
// source appears (as an adapter plugged in later would) and sends events, other MIDI traffic,
// and a gap in the sequence numbers.
//   cc -Wall -Wextra dropin/c/midi_mouse_coremidi.c dropin/c/test/coremidi_loopback.c \
//      -framework CoreMIDI -framework CoreFoundation -o /tmp/coremidi_loopback && /tmp/coremidi_loopback
#include "../midi_mouse_coremidi.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <stdio.h>

static midi_mouse_event got[8];
static int count;

static void on_event(const midi_mouse_event *e, void *context) {
  (void)context;
  if (__atomic_load_n(&count, __ATOMIC_ACQUIRE) < 8) got[count] = *e;
  __atomic_add_fetch(&count, 1, __ATOMIC_RELEASE);
}

static void run_loop_for(double seconds) { CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, false); }

static void send(MIDIEndpointRef source, const Byte *bytes, UInt16 n) {
  Byte buffer[256];
  MIDIPacketList *list = (MIDIPacketList *)buffer;
  MIDIPacket *packet = MIDIPacketListInit(list);
  MIDIPacketListAdd(list, sizeof buffer, packet, 0, n, bytes);
  MIDIReceived(source, list);
}

int main(void) {
  if (midi_mouse_coremidi_start("loopback test", on_event, NULL) != 0) {
    fprintf(stderr, "could not start listening\n");
    return 1;
  }
  run_loop_for(0.2);

  MIDIClientRef client;
  MIDIEndpointRef source;
  MIDIClientCreate(CFSTR("loopback sender"), NULL, NULL, &client);
  MIDISourceCreate(client, CFSTR("Fake MIDI mouse"), &source);
  run_loop_for(0.5); // the listener hears of the new source and connects to it

  const Byte move[] = {0xF0, 0x7D, 0x48, 0x4D, 0x05, 0x00, 0x54, 0x3D, 0x07, 0x40, 0xF7};
  const Byte note[] = {0x90, 60, 100};
  const Byte down[] = {0xF0, 0x7D, 0x48, 0x4D, 0x08, 0x01, 0x00, 0x01, 0x00, 0x00, 0xF7};
  const Byte wheel[] = {0xF0, 0x7D, 0x48, 0x4D, 0x09, 0x02, 0x00, 0x40, 0x01, 0x40, 0xF7};
  send(source, move, sizeof move);
  send(source, note, sizeof note);
  send(source, down, 6); // one message in two packets
  send(source, down + 6, sizeof down - 6);
  send(source, wheel, sizeof wheel);
  for (int i = 0; i < 20 && __atomic_load_n(&count, __ATOMIC_ACQUIRE) < 3; i++) run_loop_for(0.05);

  int n = __atomic_load_n(&count, __ATOMIC_ACQUIRE);
  int ok = n == 3 && got[0].kind == MIDI_MOUSE_MOTION && got[0].a == -300 && got[0].b == 7 &&
           got[1].kind == MIDI_MOUSE_BUTTON && got[1].button == 0 && got[1].down == 1 &&
           got[2].kind == MIDI_MOUSE_SCROLL && got[2].a == 0 && got[2].b == 1 &&
           midi_mouse_coremidi_lost() == 2 && midi_mouse_coremidi_seen();
  printf("coremidi loopback: %d events, %u lost: %s\n", n, midi_mouse_coremidi_lost(),
         ok ? "ok" : "FAILED");
  return ok ? 0 : 1;
}
