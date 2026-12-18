# AirPlay 2 Receiver for ESP32
cmake_minimum_required(VERSION 3.16)

# Product identity and defaults are selected before ESP-IDF configures Kconfig.
include(cmake/product.cmake)

set(ANYPLAY_SECURITY_PROFILE "development" CACHE STRING "development, security-test, production")
set(ANYPLAY_FLASH_ENCRYPTION "default" CACHE STRING "default, off, development, release")
set(ANYPLAY_SECURE_BOOT "default" CACHE STRING "default, off, v2")
if(AIRPLAY_PRODUCT STREQUAL "anyplay-cube")
    if(NOT ANYPLAY_SECURITY_PROFILE MATCHES "^(development|security-test|production)$")
        message(FATAL_ERROR "Unknown ANYPLAY_SECURITY_PROFILE")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS
        "${CMAKE_SOURCE_DIR}/products/anyplay-cube/security/${ANYPLAY_SECURITY_PROFILE}.defaults")
    if(NOT ANYPLAY_FLASH_ENCRYPTION MATCHES "^(default|off|development|release)$" OR
       NOT ANYPLAY_SECURE_BOOT MATCHES "^(default|off|v2)$")
        message(FATAL_ERROR "Invalid explicit security option")
    endif()
    if(ANYPLAY_SECURITY_PROFILE STREQUAL "development" AND
       (ANYPLAY_FLASH_ENCRYPTION MATCHES "^(development|release)$" OR ANYPLAY_SECURE_BOOT STREQUAL "v2"))
        message(FATAL_ERROR "Use security-test for explicit hardware security options")
    endif()
    if(ANYPLAY_SECURITY_PROFILE STREQUAL "production" AND
       (ANYPLAY_FLASH_ENCRYPTION MATCHES "^(off|development)$" OR ANYPLAY_SECURE_BOOT STREQUAL "off"))
        message(FATAL_ERROR "Production requires release encryption and Secure Boot V2")
    endif()
    if(ANYPLAY_SECURITY_PROFILE STREQUAL "security-test")
        set(_security_overrides "")
        if(ANYPLAY_SECURE_BOOT STREQUAL "v2")
            string(APPEND _security_overrides "CONFIG_SECURE_BOOT=y\nCONFIG_SECURE_BOOT_V2_ENABLED=y\nCONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES=y\n")
        endif()
        if(ANYPLAY_FLASH_ENCRYPTION STREQUAL "development")
            string(APPEND _security_overrides "CONFIG_SECURE_FLASH_ENC_ENABLED=y\nCONFIG_SECURE_FLASH_ENCRYPTION_MODE_DEVELOPMENT=y\nCONFIG_SECURE_INSECURE_ALLOW_DL_MODE=y\nCONFIG_NVS_ENCRYPTION=y\n")
        elseif(ANYPLAY_FLASH_ENCRYPTION STREQUAL "release")
            string(APPEND _security_overrides "CONFIG_SECURE_FLASH_ENC_ENABLED=y\nCONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE=y\nCONFIG_SECURE_DISABLE_ROM_DL_MODE=y\nCONFIG_NVS_ENCRYPTION=y\n")
        endif()
        file(WRITE "${CMAKE_BINARY_DIR}/security-options.defaults" "${_security_overrides}")
        list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_BINARY_DIR}/security-options.defaults")
    endif()
    if(ANYPLAY_SECURITY_PROFILE STREQUAL "production" OR ANYPLAY_SECURE_BOOT STREQUAL "v2")
        if(NOT ANYPLAY_SIGNING_KEY OR NOT IS_ABSOLUTE "${ANYPLAY_SIGNING_KEY}" OR NOT EXISTS "${ANYPLAY_SIGNING_KEY}")
            message(FATAL_ERROR "Security builds require external absolute ANYPLAY_SIGNING_KEY (RSA-3072)")
        endif()
        # Generated only in the isolated build directory; never copy the private key.
        file(WRITE "${CMAKE_BINARY_DIR}/security-key.defaults"
            "CONFIG_SECURE_BOOT_SIGNING_KEY=\"${ANYPLAY_SIGNING_KEY}\"\n")
        list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_BINARY_DIR}/security-key.defaults")
    endif()
elseif(NOT ANYPLAY_SECURITY_PROFILE STREQUAL "development")
    message(FATAL_ERROR "Production provisioning currently applies only to ANYPLAY Cube")
endif()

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

if(AIRPLAY_PRODUCT STREQUAL "anyplay-cube")
    if(ANYPLAY_SECURITY_PROFILE STREQUAL "development")
        if(CONFIG_SECURE_BOOT OR CONFIG_SECURE_FLASH_ENC_ENABLED OR CONFIG_SECURE_DISABLE_ROM_DL_MODE OR
           CONFIG_SECURE_ENABLE_SECURE_ROM_DL_MODE OR CONFIG_ANYPLAY_PRODUCTION OR CONFIG_ANYPLAY_SECURITY_TEST)
            message(FATAL_ERROR "Development sdkconfig contains automatic eFuse/security effects; rebuild --fresh")
        endif()
    else()
        if(ANYPLAY_SECURITY_PROFILE STREQUAL "production" AND
           (NOT CONFIG_ANYPLAY_PRODUCTION OR NOT CONFIG_SECURE_BOOT_V2_ENABLED OR NOT CONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE OR
            NOT CONFIG_SECURE_DISABLE_ROM_DL_MODE OR CONFIG_SECURE_BOOT_ALLOW_JTAG OR CONFIG_SECURE_BOOT_INSECURE))
            message(FATAL_ERROR "Production security configuration mismatch")
        endif()
    endif()
endif()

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
