idf_component_register(
    SRC_DIRS IIC XL9555 RGBLCD TOUCH
    INCLUDE_DIRS IIC XL9555 RGBLCD TOUCH
    REQUIRES driver esp_lcd esp_common log
)

component_compile_options(-ffast-math -O3 -Wno-error=format -Wno-format)
