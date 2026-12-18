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
    # Set by build.yml (-DFIRMWARE_BETA=ON) only for beta.yml's rolling pre-release,
    # so a board flashed from it is identifiable as a beta build rather than a
    # release or a plain dev build.
    option(FIRMWARE_BETA "Tag PROJECT_VER as a beta build" OFF)
    if(FIRMWARE_BETA)
        set(PROJECT_VER "${PROJECT_VER}-beta")
    endif()

    find_package(Git QUIET)
    if(GIT_EXECUTABLE)
        # Reconfigure (and thus re-run these commands) whenever HEAD or the index
        # changes, so switching branches/commits or staging a change picks up a
        # fresh hash/dirty state without a full clean build.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                     "${CMAKE_SOURCE_DIR}/.git/HEAD" "${CMAKE_SOURCE_DIR}/.git/index")
        execute_process(
            COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            OUTPUT_VARIABLE GIT_HASH
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE GIT_HASH_RESULT)
        if(GIT_HASH_RESULT EQUAL 0 AND GIT_HASH)
            set(PROJECT_VER "${PROJECT_VER}-g${GIT_HASH}")
            execute_process(
                COMMAND ${GIT_EXECUTABLE} status --porcelain
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE GIT_DIRTY
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
            if(GIT_DIRTY)
                set(PROJECT_VER "${PROJECT_VER}-dirty")
            endif()
        endif()
    endif()
elseif(AIRPLAY_PRODUCT STREQUAL "anyplay-cube" OR AIRPLAY_PRODUCT STREQUAL "dspbox-pro")
    include($ENV{IDF_PATH}/tools/cmake/version.cmake)
    if(NOT IDF_TARGET AND DEFINED ENV{IDF_TARGET})
        set(IDF_TARGET "$ENV{IDF_TARGET}")
    endif()
    if(IDF_TARGET STREQUAL "esp32c5")
        set(product_idf "6.1.0")
        set(board_defaults "config/sdkconfig.defaults.c5-wroom")
        set(product_defaults "products/${AIRPLAY_PRODUCT}/sdkconfig.defaults.esp32c5")
    else()
        set(product_idf "5.5.5")
        set(board_defaults "config/sdkconfig.defaults.esp32s3")
        set(product_defaults "products/${AIRPLAY_PRODUCT}/sdkconfig.defaults")
    endif()
    if(NOT "${IDF_VERSION_MAJOR}.${IDF_VERSION_MINOR}.${IDF_VERSION_PATCH}" STREQUAL "${product_idf}")
        message(FATAL_ERROR "Product firmware for this target requires ESP-IDF ${product_idf}")
    endif()
    set(AIRPLAY_PROJECT_NAME "${AIRPLAY_PRODUCT}")
    file(READ "${CMAKE_SOURCE_DIR}/products/${AIRPLAY_PRODUCT}/version.txt" PROJECT_VER)
    string(STRIP "${PROJECT_VER}" PROJECT_VER)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/products/${AIRPLAY_PRODUCT}/version.txt")
    set(SDKCONFIG_DEFAULTS
        "${CMAKE_SOURCE_DIR}/config/sdkconfig.defaults;${CMAKE_SOURCE_DIR}/${board_defaults};${CMAKE_SOURCE_DIR}/${product_defaults}")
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
