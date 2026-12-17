if(DEFINED ENV{VOICE_BUTTON_LANG} AND "$ENV{VOICE_BUTTON_LANG}" STREQUAL "en")
    set(UI_FONT_SRC "ui_font_data_en.c")
else()
    set(UI_FONT_SRC "ui_font_data.c")
endif()

idf_component_register(SRCS "main.c" "bsp_display.c" "app_state.c" "ui_render.c" "${UI_FONT_SRC}"
    INCLUDE_DIRS "."
    REQUIRES esp_hid bt nvs_flash esp_adc esp_lcd esp_driver_spi esp_driver_gpio esp_driver_ledc esp_timer esp_pm
    EMBED_FILES "../assets/flower.bin")
