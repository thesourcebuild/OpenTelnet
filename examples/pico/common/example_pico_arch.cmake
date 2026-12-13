# The cyw43 architecture the Pico W examples link, from OTELNET_PICO_POLL:
#   ON (the default)  pico_cyw43_arch_lwip_poll: lwIP and the WiFi driver run when the main
#                     loop polls, on each pass (OTELNET_PICO_POLL(), ports/pico_w)
#   OFF               pico_cyw43_arch_lwip_threadsafe_background: they run in the background
# Each example's CMakeLists.txt includes it, in its own folder's build and in OpenTelnet's
# (CMakePresets.json: pico-w and pico2-w poll, pico-w-background and pico2-w-background
# don't). A build directory keeps the choice: change it with -DOTELNET_PICO_POLL=ON or OFF.
option(OTELNET_PICO_POLL
       "Pico W examples: lwIP run from the main loop (pico_cyw43_arch_lwip_poll); OFF: in the background (pico_cyw43_arch_lwip_threadsafe_background)"
       ON)
if(OTELNET_PICO_POLL)
  set(EXAMPLE_PICO_ARCH pico_cyw43_arch_lwip_poll)
else()
  set(EXAMPLE_PICO_ARCH pico_cyw43_arch_lwip_threadsafe_background)
endif()
