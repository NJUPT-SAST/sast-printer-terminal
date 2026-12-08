set(protocol "${CMAKE_CURRENT_LIST_DIR}/../../esp12f_bridge")
idf_component_register(
    SRCS "bridge_main.cpp" "goprint_http.cpp" "bridge_ota.cpp" "stm32_feed.cpp" "${protocol}/src/protocol.cpp"
    INCLUDE_DIRS "." "${protocol}/include"
    PRIV_INCLUDE_DIRS "../../sast_printer_screen_prj/Core/Inc"
    REQUIRES esp_driver_gpio esp_driver_uart esp_wifi esp_event esp_netif nvs_flash esp_timer
             esp_http_client esp_https_ota app_update esp_partition mbedtls json
)

if(BRIDGE_USB_FIXTURE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        BRIDGE_USB_FIXTURE=1 BRIDGE_UART_PORT=0 BRIDGE_UART_TX=1 BRIDGE_UART_RX=3)
endif()

if(BRIDGE_UART_RX_PROBE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BRIDGE_UART_RX_PROBE=1)
endif()

if(BRIDGE_OTA_CONFIG_DIR)
    target_include_directories(${COMPONENT_LIB} PRIVATE "${BRIDGE_OTA_CONFIG_DIR}")
endif()
