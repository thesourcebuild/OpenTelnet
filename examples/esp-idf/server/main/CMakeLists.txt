# The example's own code and what the examples share (examples/common, examples/esp-idf/common).
set(COMMON ${CMAKE_CURRENT_LIST_DIR}/../../../common)
set(IDF_COMMON ${CMAKE_CURRENT_LIST_DIR}/../../common)
idf_component_register(SRCS "main.c"
                            "${IDF_COMMON}/example_idf.c"
                            "${COMMON}/example_log.c"
                            "${COMMON}/example_comport.c"
                            "${COMMON}/example_session.c"
                       INCLUDE_DIRS "." "${COMMON}" "${IDF_COMMON}"
                       REQUIRES otelnet esp_wifi esp_netif esp_event esp_timer nvs_flash)
