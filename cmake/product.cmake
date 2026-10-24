# Keep upstream's generic board workflow usable without a product selection.
set(AIRPLAY_PRODUCT "generic" CACHE STRING "generic, anyplay-cube, or dspbox-pro")
set_property(CACHE AIRPLAY_PRODUCT PROPERTY STRINGS generic anyplay-cube dspbox-pro)
file(READ "${CMAKE_SOURCE_DIR}/version.txt" UPSTREAM_VERSION)
string(STRIP "${UPSTREAM_VERSION}" UPSTREAM_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/version.txt")

if(AIRPLAY_PRODUCT STREQUAL "generic")
    set(AIRPLAY_PROJECT_NAME "airplay2-receiver")
    set(PROJECT_VER "${UPSTREAM_VERSION}")
elseif(AIRPLAY_PRODUCT STREQUAL "anyplay-cube" OR AIRPLAY_PRODUCT STREQUAL "dspbox-pro")
    include($ENV{IDF_PATH}/tools/cmake/version.cmake)
    if(NOT "${IDF_VERSION_MAJOR}.${IDF_VERSION_MINOR}.${IDF_VERSION_PATCH}" STREQUAL "5.5.5")
        message(FATAL_ERROR "Product firmware requires ESP-IDF 5.5.5")
    endif()
    set(AIRPLAY_PROJECT_NAME "${AIRPLAY_PRODUCT}")
    file(READ "${CMAKE_SOURCE_DIR}/products/${AIRPLAY_PRODUCT}/version.txt" PROJECT_VER)
    string(STRIP "${PROJECT_VER}" PROJECT_VER)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/products/${AIRPLAY_PRODUCT}/version.txt")
    set(SDKCONFIG_DEFAULTS
        "${CMAKE_SOURCE_DIR}/config/sdkconfig.defaults;${CMAKE_SOURCE_DIR}/config/sdkconfig.defaults.esp32s3;${CMAKE_SOURCE_DIR}/products/${AIRPLAY_PRODUCT}/sdkconfig.defaults")
    # Prevent accidental sharing of root sdkconfig when invoking idf.py directly.
    if(NOT SDKCONFIG)
        set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
    endif()
else()
    message(FATAL_ERROR "Unknown AIRPLAY_PRODUCT: ${AIRPLAY_PRODUCT}")
endif()

add_compile_definitions(
    PRODUCT_ID="${AIRPLAY_PRODUCT}"
    FIRMWARE_VERSION="${PROJECT_VER}"
    UPSTREAM_VERSION="${UPSTREAM_VERSION}")
