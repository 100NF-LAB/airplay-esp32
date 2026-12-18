# Display component
# Supports:
#   - OLED displays (SSD1306, SH1106, SSD1309, SH1107) via u8g2
#   - ST7789 TFT via esp_lcd + LVGL 9 (esp_lvgl_port)
#
# When disabled, only the stub is compiled.

set(ldfragments "")
if(CONFIG_DISPLAY_DRIVER_ST7789)
    list(APPEND ldfragments "lvgl_mem.lf")
endif()

idf_component_register(
    SRCS "display_stub.c"
    INCLUDE_DIRS "include"
    LDFRAGMENTS ${ldfragments}
)

if(CONFIG_DISPLAY_ENABLED)
    if(CONFIG_DISPLAY_DRIVER_ST7789)
        target_sources(${COMPONENT_LIB} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/display_st7789.c")
        target_link_libraries(${COMPONENT_LIB} PRIVATE
            idf::esp_lcd
            idf::esp_driver_gpio
            idf::esp_driver_spi
            idf::esp_timer
            idf::espressif__esp_lvgl_port
            idf::spiffs_storage)
    elseif(CONFIG_PRODUCT_DSPBOX_PRO)
        target_sources(${COMPONENT_LIB} PRIVATE
            "${PROJECT_DIR}/main/products/dspbox_pro/display.c")
        target_link_libraries(${COMPONENT_LIB} PRIVATE
            idf::u8g2
            idf::u8g2-hal-esp-idf
            idf::esp_timer)

        # Build-time BMP → 1bpp XBM embed for the OLED boot splash.
        # Generated at CMake configure time (reliable under PlatformIO/ninja);
        # CMAKE_CONFIGURE_DEPENDS re-runs configure when the BMP or script
        # changes so the next build always embeds the latest image.
        if(CONFIG_DISPLAY_SPLASH)
            if(NOT PROJECT_DIR)
                set(PROJECT_DIR "${CMAKE_SOURCE_DIR}")
            endif()
            set(_splash_rel "${CONFIG_DISPLAY_SPLASH_IMAGE}")
            # Strip accidental quotes from the Kconfig string value.
            string(REPLACE "\"" "" _splash_rel "${_splash_rel}")
            set(_splash_bmp "${PROJECT_DIR}/${_splash_rel}")
            set(_splash_gen "${CMAKE_CURRENT_BINARY_DIR}/splash_bitmap.c")
            set(_splash_py "${PROJECT_DIR}/main/products/dspbox_pro/make_splash.py")

            if(DEFINED PYTHON AND EXISTS "${PYTHON}")
                set(_splash_python "${PYTHON}")
            elseif(DEFINED Python3_EXECUTABLE)
                set(_splash_python "${Python3_EXECUTABLE}")
            else()
                find_program(_splash_python NAMES python python3 REQUIRED)
            endif()

            if(NOT EXISTS "${_splash_bmp}")
                message(FATAL_ERROR
                    "DISPLAY_SPLASH image not found: ${_splash_bmp}")
            endif()

            execute_process(
                COMMAND "${_splash_python}" "${_splash_py}"
                        "${_splash_bmp}" "${_splash_gen}"
                RESULT_VARIABLE _splash_rc
                OUTPUT_VARIABLE _splash_out
                ERROR_VARIABLE _splash_err)
            if(NOT _splash_rc EQUAL 0)
                message(FATAL_ERROR
                    "make_splash.py failed (${_splash_rc}): ${_splash_err}")
            endif()
            message(STATUS "${_splash_out}")

            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                "${_splash_bmp}" "${_splash_py}")

            target_sources(${COMPONENT_LIB} PRIVATE "${_splash_gen}")
            target_compile_definitions(${COMPONENT_LIB} PRIVATE
                DISPLAY_SPLASH_EMBEDDED=1)
        endif()

        # Optional mode-icon BMPs under assets/mode/ — text fallback if absent.
        # Always watch the expected paths so dropping BMPs in later re-runs
        # configure and embeds them.
        if(NOT PROJECT_DIR)
            set(PROJECT_DIR "${CMAKE_SOURCE_DIR}")
        endif()
        set(_mode_dir "${PROJECT_DIR}/products/dspbox-pro/assets/mode")
        if(NOT DEFINED _splash_python)
            if(DEFINED PYTHON AND EXISTS "${PYTHON}")
                set(_splash_python "${PYTHON}")
            else()
                find_program(_splash_python NAMES python python3)
            endif()
        endif()
        set(_mode_py "${PROJECT_DIR}/main/products/dspbox_pro/make_splash.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${_mode_dir}/MODE_BT.bmp"
            "${_mode_dir}/MODE_AIRPLAY.bmp"
            "${_mode_dir}/MODE_USB.bmp"
            "${_mode_dir}/MODE_AUX.bmp"
            "${_mode_py}")
        foreach(_mode_pair IN ITEMS
                "MODE_BT.bmp|mode_bt|DISPLAY_MODE_ICON_BT"
                "MODE_AIRPLAY.bmp|mode_airplay|DISPLAY_MODE_ICON_AIRPLAY"
                "MODE_USB.bmp|mode_usb|DISPLAY_MODE_ICON_USB"
                "MODE_AUX.bmp|mode_aux|DISPLAY_MODE_ICON_AUX")
            string(REPLACE "|" ";" _mode_parts "${_mode_pair}")
            list(GET _mode_parts 0 _mode_file)
            list(GET _mode_parts 1 _mode_prefix)
            list(GET _mode_parts 2 _mode_def)
            set(_mode_bmp "${_mode_dir}/${_mode_file}")
            if(EXISTS "${_mode_bmp}" AND _splash_python)
                set(_mode_gen
                    "${CMAKE_CURRENT_BINARY_DIR}/${_mode_prefix}_bitmap.c")
                execute_process(
                    COMMAND "${_splash_python}" "${_mode_py}"
                            "${_mode_bmp}" "${_mode_gen}" "${_mode_prefix}"
                    RESULT_VARIABLE _mode_rc
                    OUTPUT_VARIABLE _mode_out
                    ERROR_VARIABLE _mode_err)
                if(_mode_rc EQUAL 0)
                    message(STATUS "mode icon: ${_mode_out}")
                    target_sources(${COMPONENT_LIB} PRIVATE "${_mode_gen}")
                    target_compile_definitions(${COMPONENT_LIB} PRIVATE
                        ${_mode_def}=1)
                else()
                    message(WARNING
                        "mode icon ${_mode_file} convert failed: ${_mode_err}")
                endif()
            endif()
        endforeach()
    else()
        target_sources(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/display.c")
        target_link_libraries(${COMPONENT_LIB} PRIVATE idf::u8g2 idf::u8g2-hal-esp-idf idf::esp_timer)
    endif()

    target_include_directories(${COMPONENT_LIB} PRIVATE
        "${PROJECT_DIR}/main/rtsp"
        "${PROJECT_DIR}/main/audio"
        "${PROJECT_DIR}/main"
        "${PROJECT_DIR}/components/boards"
        "${PROJECT_DIR}/components/board_utils"
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )
endif()
