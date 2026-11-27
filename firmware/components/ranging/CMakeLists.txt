idf_component_register(SRCS "ranging.cpp"
                       INCLUDE_DIRS "include" "../../../include"
                       REQUIRES driver esp_timer esp_rom lwip)
