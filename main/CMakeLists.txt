file(GLOB APP_SRCS "*.c" "apps/*.c" "fonts/*.c")

idf_component_register(
    SRCS ${APP_SRCS}
    INCLUDE_DIRS "." "apps"
    EMBED_TXTFILES "www/upload.html" "www/wifi.html" "www/diag.html"
    REQUIRES lvgl esp_new_jpeg esp_lcd driver esp_wifi esp_netif esp_event nvs_flash
             esp_http_server esp_timer fatfs sdmmc esp_driver_sdmmc app_update esp_app_format
             esp_https_ota esp_http_client mbedtls)
# the crash record (diag.c) runs before the panic handler of ESP-IDF
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
