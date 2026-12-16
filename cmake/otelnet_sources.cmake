# OpenTelnet's C sources (the files of src/), for every build that compiles them: the root
# CMakeLists.txt, the Pico W port (ports/pico_w) and the ESP-IDF component
# (ports/esp_idf/otelnet). Each prefixes them with its path to src/. And the public headers,
# which the root CMakeLists.txt installs: every header of src/ but the library's own
# (otelnet_internal.h) and the Arduino port's (otelnet_arduino.h).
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
  otelnet_opt_mssp.c
  otelnet_opt_gmcp.c
  otelnet_opt_zmp.c
  otelnet_server.c
  otelnet_client.c
)

set(OTELNET_HEADER_FILES
  otelnet.h
  otelnet_version.h
  otelnet_opcodes.h
  otelnet_core.h
  otelnet_opt_binary.h
  otelnet_opt_echo.h
  otelnet_opt_sga.h
  otelnet_opt_status.h
  otelnet_opt_tm.h
  otelnet_opt_eor.h
  otelnet_opt_naws.h
  otelnet_opt_ttype.h
  otelnet_opt_tspeed.h
  otelnet_opt_xdisploc.h
  otelnet_opt_lflow.h
  otelnet_opt_environ.h
  otelnet_opt_charset.h
  otelnet_opt_linemode.h
  otelnet_opt_comport.h
  otelnet_opt_mssp.h
  otelnet_opt_gmcp.h
  otelnet_opt_zmp.h
  otelnet_server.h
  otelnet_client.h
)
