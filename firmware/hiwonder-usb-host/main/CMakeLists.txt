idf_component_register(
    SRCS
        "main.cpp"
        "display_status.cpp"
        "network_control.cpp"
        "web_dashboard.cpp"
        "servo_updater.cpp"
        "config_store.cpp"
        "chica_config.cpp"
        "chica_controller.cpp"
        "servo2040_protocol.c"
        "chica/apk_model.cpp"
        "chica/pulse_conversion.cpp"
    INCLUDE_DIRS "." "chica"
    REQUIRES usb esp_wifi esp_netif esp_http_server nvs_flash fatfs lwip hiwonder_bsp
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
