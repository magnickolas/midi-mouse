// midi_mouse_send [list | DEST_INDEX script]
// Stands in for the adapter on a Mac: sends MIDI mouse messages
// (F0 7D 48 4D seq kind a_lo a_hi b_lo b_hi F7) to a CoreMIDI destination,
// e.g. an iPhone on a cable once it is enabled in Audio MIDI Setup (Window >
// Show Audio Window, select the iPhone, Enable).
// Build: cc -O2 tools/midi_mouse_send.c -framework CoreMIDI -framework CoreFoundation -o midi_mouse_send
//   list      the destinations
//   N square  move the pointer in a square for 4 s (camera turns)
//   N click   left click; N rclick right press 1 s; N wheel one detent up
#include <CoreMIDI/CoreMIDI.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static MIDIPortRef out;
static MIDIEndpointRef dest;
static unsigned char seq;

static void raw(int kind, Byte a_lo, Byte a_hi, Byte b_lo, Byte b_hi) {
  Byte m[11] = {0xF0, 0x7D, 0x48, 0x4D, seq, (Byte)kind, a_lo, a_hi, b_lo, b_hi, 0xF7};
  seq = (seq + 1) & 0x7F;
  Byte buf[256];
  MIDIPacketList* pl = (MIDIPacketList*)buf;
  MIDIPacket* p = MIDIPacketListInit(pl);
  MIDIPacketListAdd(pl, sizeof buf, p, 0, sizeof m, m);
  MIDISend(out, dest, pl);
}

// Motion and scroll: two values, 14 bits offset by 8192.
static void send(int kind, int a, int b) {
  a += 8192; b += 8192;
  raw(kind, a & 0x7F, a >> 7, b & 0x7F, b >> 7);
}
static void button(int n, int down) { raw(1, (Byte)n, (Byte)down, 0, 0); }

int main(int argc, char** argv) {
  if (argc < 2 || !strcmp(argv[1], "list")) {
    for (ItemCount i = 0; i < MIDIGetNumberOfDestinations(); i++) {
      CFStringRef name = NULL;
      MIDIObjectGetStringProperty(MIDIGetDestination(i), kMIDIPropertyDisplayName, &name);
      char s[256] = "?";
      if (name) CFStringGetCString(name, s, sizeof s, kCFStringEncodingUTF8);
      printf("%lu  %s\n", (unsigned long)i, s);
    }
    return 0;
  }
  dest = MIDIGetDestination(atoi(argv[1]));
  if (!dest) { fprintf(stderr, "no such destination\n"); return 1; }
  MIDIClientRef c;
  MIDIClientCreate(CFSTR("midi_mouse_send"), NULL, NULL, &c);
  MIDIOutputPortCreate(c, CFSTR("out"), &out);
  const char* what = argc > 2 ? argv[2] : "square";
  if (!strcmp(what, "square")) {
    int dx[] = {1, 0, -1, 0}, dy[] = {0, 1, 0, -1};
    for (int side = 0; side < 4; side++)
      for (int i = 0; i < 125; i++) { send(0, 8 * dx[side], 8 * dy[side]); usleep(8000); }
  } else if (!strcmp(what, "click")) {
    button(0, 1); usleep(50000); button(0, 0);
  } else if (!strcmp(what, "rclick")) {
    button(1, 1); sleep(1); button(1, 0);
  } else if (!strcmp(what, "wheel")) {
    send(2, 0, 1);
  }
  usleep(200000);
  return 0;
}
