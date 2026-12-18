# WROOM-1 with PSRAM. Reserve LP UART 4/5, UART0 11/12 and USB 13/14.
# The board uses the BOOT key on 28, and only high-impedance loads on
# 7 (RGB DIN) and 26 (auxiliary low). No external driver on these straps.
set(c5_signal_pins 0 1 2 6 8 9 10 23 24)
set(c5_signals LED_RGB_GPIO)
if(CONFIG_PRODUCT_ANYPLAY_CUBE)
    list(APPEND c5_signals I2S_BCK_IO I2S_WS_IO I2S_DO_IO I2S_GND_IO
        BT_UART_TX_GPIO BT_UART_RX_GPIO CUBE_BUTTON_GPIO CUBE_TX_EN_GPIO
        CUBE_TX_BOOT_GPIO CUBE_PDM_CLK_GPIO CUBE_PDM_DATA_GPIO)
    if(NOT CONFIG_I2S_SCK_IO EQUAL -1 OR NOT CONFIG_I2S_VCC_IO EQUAL -1)
        message(FATAL_ERROR "C5 Cube uses a three-wire I2S link and external transmitter power")
    endif()
else()
    list(APPEND c5_signals SPDIF_DO_IO BT_SOC_UART_TX_GPIO BT_SOC_UART_RX_GPIO
        RGB_SEL_GPIO DISPLAY_I2C_SDA DISPLAY_I2C_SCL)
endif()
foreach(signal IN LISTS c5_signals)
    set(pin "${CONFIG_${signal}}")
    if(NOT pin IN_LIST c5_signal_pins AND
       NOT (signal STREQUAL "CUBE_BUTTON_GPIO" AND pin STREQUAL "28") AND
       NOT (signal STREQUAL "LED_RGB_GPIO" AND pin STREQUAL "7") AND
       NOT (signal STREQUAL "I2S_GND_IO" AND pin STREQUAL "26"))
        message(FATAL_ERROR "C5 ${signal} on unavailable GPIO ${pin}")
    endif()
    if(DEFINED c5_owner_${pin})
        message(FATAL_ERROR "C5 GPIO ${pin} collision: ${c5_owner_${pin}} and ${signal}")
    endif()
    set(c5_owner_${pin} "${signal}")
endforeach()
