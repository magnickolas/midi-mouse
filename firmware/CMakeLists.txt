cmake_minimum_required(VERSION 3.13)

# Or -DPICO_BOARD=waveshare_rp2350_usb_a (src/board.h).
set(PICO_BOARD adafruit_feather_rp2040_usb_host CACHE STRING "")
if(NOT DEFINED PICO_PIO_USB_PATH AND DEFINED ENV{PICO_PIO_USB_PATH})
  set(PICO_PIO_USB_PATH $ENV{PICO_PIO_USB_PATH})
endif()
include(pico_sdk_import.cmake)

project(midi_mouse_adapter C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_executable(midi_mouse_adapter src/main.c src/midi_bridge.c src/mouse_hid.c src/usb_descriptors.c)
target_include_directories(midi_mouse_adapter PRIVATE src)
target_compile_options(midi_mouse_adapter PRIVATE -Wall -Wextra -O2)
option(ADAPTER_DEBUG "Report what the USB host sees through the MIDI port" OFF)
if(ADAPTER_DEBUG)
  target_compile_definitions(midi_mouse_adapter PRIVATE ADAPTER_DEBUG=1)
endif()
target_link_libraries(midi_mouse_adapter PRIVATE
  pico_stdlib pico_multicore pico_unique_id
  tinyusb_device tinyusb_host tinyusb_pico_pio_usb)
# No serial console: both USB ports are taken.
if(PICO_BOARD STREQUAL "waveshare_rp2350_usb_a")
  # Its status light is a WS2812.
  pico_generate_pio_header(midi_mouse_adapter ${CMAKE_CURRENT_LIST_DIR}/src/ws2812.pio)
  target_link_libraries(midi_mouse_adapter PRIVATE hardware_pio)
endif()
pico_enable_stdio_usb(midi_mouse_adapter 0)
pico_enable_stdio_uart(midi_mouse_adapter 0)
pico_add_extra_outputs(midi_mouse_adapter)
