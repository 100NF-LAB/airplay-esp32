# Catch reused/hand-edited sdkconfig files before creating a mislabeled image.
if(AIRPLAY_PRODUCT STREQUAL "anyplay-cube" AND NOT CONFIG_PRODUCT_ANYPLAY_CUBE)
    message(FATAL_ERROR "ANYPLAY Cube sdkconfig mismatch; run scripts/product.py build anyplay-cube --fresh")
elseif(AIRPLAY_PRODUCT STREQUAL "dspbox-pro" AND NOT CONFIG_PRODUCT_DSPBOX_PRO)
    message(FATAL_ERROR "DSPBOX sdkconfig mismatch; run scripts/product.py build dspbox-pro --fresh")
elseif(AIRPLAY_PRODUCT STREQUAL "generic" AND (CONFIG_PRODUCT_ANYPLAY_CUBE OR CONFIG_PRODUCT_DSPBOX_PRO))
    message(FATAL_ERROR "Product sdkconfig requires an explicit AIRPLAY_PRODUCT")
endif()
if(AIRPLAY_PRODUCT STREQUAL "anyplay-cube")
    if(NOT CONFIG_AUDIO_OUTPUT_I2S OR NOT CONFIG_BT_UART_ENABLED OR
       CONFIG_BT_SOC_UART_ENABLE OR CONFIG_DAC_CONTROLS_VOLUME OR CONFIG_DISPLAY_ENABLED)
        message(FATAL_ERROR
            "ANYPLAY Cube requires I2S, external ESP32 UART control, software-volume fallback and no display")
    endif()
elseif(AIRPLAY_PRODUCT STREQUAL "dspbox-pro")
    if(NOT CONFIG_AUDIO_OUTPUT_SPDIF OR NOT CONFIG_BT_SOC_UART_ENABLE OR
       NOT CONFIG_DAC_CONTROLS_VOLUME OR NOT CONFIG_DISPLAY_ENABLED OR
       NOT CONFIG_DISPLAY_DRIVER_SH1106 OR CONFIG_BT_UART_ENABLED)
        message(FATAL_ERROR
            "DSPBOX Pro requires S/PDIF, BP1048 UART volume control and an SH1106 display")
    endif()
endif()
if(NOT AIRPLAY_PRODUCT STREQUAL "generic")
    if(NOT IDF_TARGET STREQUAL "esp32s3")
        message(FATAL_ERROR "Both product mainboards require IDF_TARGET=esp32s3")
    endif()
    if(NOT CONFIG_ESPTOOLPY_FLASHMODE STREQUAL "dio" OR
       NOT CONFIG_ESPTOOLPY_FLASHFREQ STREQUAL "80m" OR
       NOT CONFIG_ESPTOOLPY_FLASHSIZE STREQUAL "16MB" OR
       NOT CONFIG_SPIRAM_MODE_OCT)
        message(FATAL_ERROR "Product hardware requires DIO / 80 MHz / 16 MB / Octal PSRAM")
    endif()
endif()
