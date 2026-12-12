# OpenTelnet's C sources (the files of src/), for every build that compiles them: the root
# CMakeLists.txt, the Pico W port (ports/pico_w) and the ESP-IDF component
# (ports/esp_idf/otelnet). Each prefixes them with its path to src/.
set(OTELNET_SOURCE_FILES
  otelnet_opcodes.c
  otelnet_core.c
  otelnet_opt_binary.c
  otelnet_opt_echo.c
  otelnet_opt_sga.c
  otelnet_opt_status.c
  otelnet_opt_tm.c
  otelnet_opt_eor.c
  otelnet_opt_naws.c
  otelnet_opt_ttype.c
  otelnet_opt_tspeed.c
  otelnet_opt_xdisploc.c
  otelnet_opt_lflow.c
  otelnet_opt_environ.c
  otelnet_opt_charset.c
  otelnet_opt_linemode.c
  otelnet_opt_comport.c
  otelnet_server.c
  otelnet_client.c
)
