# AirPlay 2 Receiver for ESP32
cmake_minimum_required(VERSION 3.16)

# Product identity and defaults are selected before ESP-IDF configures Kconfig.
include(cmake/product.cmake)

# Add components directory
set(EXTRA_COMPONENT_DIRS "${CMAKE_SOURCE_DIR}/components")

include($ENV{IDF_PATH}/tools/cmake/version.cmake)
if(IDF_VERSION_MAJOR LESS 5 OR (IDF_VERSION_MAJOR EQUAL 5 AND IDF_VERSION_MINOR LESS 5))
    message(WARNING
        "ESP-IDF ${IDF_VERSION_MAJOR}.${IDF_VERSION_MINOR}.${IDF_VERSION_PATCH} detected. "
        "This project is developed and tested against ESP-IDF >= 5.5. "
        "Older versions may require workarounds (e.g. for hosted-WiFi Kconfig symbols on ESP32-P4). "
        "Please upgrade with: cd $ENV{IDF_PATH} && git fetch && git checkout v5.5.2 && ./install.sh")
endif()

# Board configs live in config/, so ESP-IDF no longer finds sdkconfig.defaults
# by itself — it only auto-detects one at the project root. Without this a bare
# "idf.py build" would silently configure with no defaults at all instead of
# failing, so restore the base layer when the caller has not chosen one.
if(NOT SDKCONFIG_DEFAULTS AND NOT DEFINED ENV{SDKCONFIG_DEFAULTS})
    set(SDKCONFIG_DEFAULTS "${CMAKE_SOURCE_DIR}/config/sdkconfig.defaults")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(${AIRPLAY_PROJECT_NAME} VERSION ${PROJECT_VER})

include(cmake/product_validate.cmake)

include(cmake/fix_usb_device_uac_platformio.cmake)

# Build a SPIFFS image from data/ and flash it alongside the firmware.
# Partition label "storage" matches partitions.csv. Used by:
#   - components/dac_tas57xx/ (HybridFlow DAC firmware)
#   - components/display/     (ST7789 background image)
# Flash firmware + SPIFFS together with: idf.py build flash
if(AIRPLAY_PRODUCT STREQUAL "generic")
    spiffs_create_partition_image(storage "${CMAKE_SOURCE_DIR}/data" FLASH_IN_PROJECT)
else()
    # Staging is build-local and refreshed before every SPIFFS image generation.
    set(_product_data "${CMAKE_BINARY_DIR}/product-data")
    file(MAKE_DIRECTORY "${_product_data}")
    add_custom_target(product_web_assets
        COMMAND "${PYTHON}" "${CMAKE_SOURCE_DIR}/scripts/product.py"
            stage-assets ${AIRPLAY_PRODUCT} --destination "${_product_data}"
        VERBATIM)
    spiffs_create_partition_image(storage "${_product_data}"
        FLASH_IN_PROJECT DEPENDS product_web_assets)
endif()
