set( SRC_FILES
    "main.c"
    "alac_magic_cookie.c"
    "settings.c"
    "audio/audio_receiver.c"
    "audio/audio_stream.c"
    "audio/audio_stream_realtime.c"
    "audio/audio_stream_buffered.c"
    "audio/audio_decoder.c"
    "audio/audio_buffer.c"
    "audio/audio_timing.c"
    "audio/audio_crypto.c"
    "audio/audio_resample.c"
    "rtsp/rtsp_server.c"
    "rtsp/rtsp_conn.c"
    "rtsp/rtsp_message.c"
    "rtsp/rtsp_handlers.c"
    "rtsp/rtsp_fairplay.c"
    "rtsp/rtsp_crypto.c"
    "rtsp/rtsp_rsa.c"
    "rtsp/rtsp_events.c"
    "plist/plist_xml.c"
    "plist/bplist_parser.c"
    "plist/bplist_builder.c"
    "plist/base64.c"
    "hap/hap.c"
    "hap/hap_pair_verify.c"
    "hap/hap_pair_setup.c"
    "hap/hap_crypto.c"
    "hap/srp.c"
    "hap/tlv8.c"
    "network/wifi.c"
    "network/hostname.c"
    "network/hostname_api.c"
    "network/mdns_airplay.c"
    "services/airplay_identity.c"
    "network/ptp_clock.c"
    "network/ntp_clock.c"
    "network/socket_utils.c"
    "network/web_server.c"
    "network/ota.c"
    "network/dns_server.c"
    "network/log_stream.c"
    "led.c"
    "audio/eq_events.c"
    "buttons.c"
    "playback_control.c"
    "dacp_client.c"
)

# Select audio output implementation at compile time. audio_output_common.c
# carries weak defaults for the optional entry points, so a backend only has
# to implement what it actually supports.
list(APPEND SRC_FILES "audio/audio_output_common.c")
if(CONFIG_AUDIO_OUTPUT_SPDIF)
    list(APPEND SRC_FILES "audio/audio_output_spdif.c")
elseif(CONFIG_AUDIO_OUTPUT_USB)
    list(APPEND SRC_FILES "audio/audio_output_usb.c")
else()
    list(APPEND SRC_FILES "audio/audio_output.c")
endif()

# Bluetooth A2DP sink (only available on ESP32 with Classic BT)
if(CONFIG_BT_A2DP_ENABLE)
    list(APPEND SRC_FILES "audio/a2dp_sink.c")
    list(APPEND SRC_FILES "bt_coex.c")
endif()

# W5500 SPI Ethernet
if(CONFIG_ETH_W5500_ENABLED)
    list(APPEND SRC_FILES "network/ethernet.c")
endif()

# Product backends are exclusive and share only the runtime hook interface.
list(APPEND SRC_FILES "products/product_runtime.c")
if(CONFIG_PRODUCT_ANYPLAY_CUBE OR CONFIG_PRODUCT_DSPBOX_PRO)
    list(APPEND SRC_FILES
        "services/airplay_identity_api.c"
        "services/device_time.c"
        "services/night_mode.c"
        "services/time_night_api.c")
endif()
if(CONFIG_PRODUCT_ANYPLAY_CUBE)
    list(APPEND SRC_FILES
        "services/connect_crypto.c"
        "services/connect_ota.c"
        "services/connect_service.c"
        "products/anyplay_cube/button.c"
        "products/anyplay_cube/factory_reset.c"
        "products/anyplay_cube/button_config.c"
        "products/anyplay_cube/button_gesture.c"
        "audio/software_eq.c"
        "audio/software_eq_dsp.c"
        "audio/software_eq_api.c"
        "products/anyplay_cube/bt_uart.c"
        "products/anyplay_cube/indicators.c"
        "products/anyplay_cube/indicator_colors.c"
        "products/anyplay_cube/logo_delay.c"
        "products/anyplay_cube/calibration.c"
        "products/anyplay_cube/calibration_math.c"
        "products/anyplay_cube/bt_output_policy.c"
        "products/anyplay_cube/name_follow.c"
        "products/anyplay_cube/name_follow_api.c"
        "products/anyplay_cube/uart_frame.c")
elseif(CONFIG_PRODUCT_DSPBOX_PRO AND CONFIG_BT_SOC_UART_ENABLE)
    list(APPEND SRC_FILES
        "products/dspbox_pro/bt_soc_uart.c"
        "products/dspbox_pro/gbk_utf8.c")
endif()
if(CONFIG_ANYPLAY_CUBE_USB_HOST)
    list(APPEND SRC_FILES
        "audio/usb_host_output.c"
        "audio/output_route.c"
        "audio/output_route_api.c")
endif()
if(CONFIG_BT_UART_ENABLED AND CONFIG_BT_SOC_UART_ENABLE)
    message(FATAL_ERROR "Both product UART backends cannot be enabled")
endif()

set( INC_DIRS
    "services"
    "products"
    "products/anyplay_cube"
    "products/dspbox_pro"
    "." 
    "audio" 
    "rtsp" 
    "plist" 
    "hap" 
    "network"
)

set( DEPS
    driver
    nvs_flash
    esp_wifi
    esp_netif
    esp_event
    esp_ringbuf
    esp_driver_i2s
    esp_driver_uart
    esp_timer
    esp_http_server
    esp_http_client
    app_update
    efuse
    json
    mbedtls
    esp_driver_ledc
    boards
    dac
    dac_tas58xx
    dac_tas57xx
    display
    audio-resampler
    esp_eth
    spiffs_storage
)

# Native USB Host is optional, independently of Cube's Bluetooth and EQ.
if(CONFIG_ANYPLAY_CUBE_USB_HOST)
    list(APPEND DEPS usb usb_host_uac)
endif()
# Bluetooth component only needed when A2DP is enabled
#if(CONFIG_BT_A2DP_ENABLE)
    list(APPEND DEPS bt)
#endif()

# Ethernet component only needed when W5500 is enabled
#if(CONFIG_ETH_W5500_ENABLED)
    list(APPEND DEPS esp_eth)
#endif()

idf_component_register(
    SRCS ${SRC_FILES}
    INCLUDE_DIRS ${INC_DIRS}
    PRIV_REQUIRES ${DEPS}
)

# Enable function wrapping for abort() to intercept panics and mute GPIO
if(CONFIG_BOARD_SQUEEZEAMP_COMMON)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=abort")
endif()
