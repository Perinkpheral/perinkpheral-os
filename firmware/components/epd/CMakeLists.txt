idf_component_register(SRCS "epd.c" "refresh_policy.c" "frame_box.c" "display.c"
                       INCLUDE_DIRS "include"
                       REQUIRES deadlines board esp_driver_gpio esp_driver_spi esp_timer esp_pm hal soc)
