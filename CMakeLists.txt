cmake_minimum_required(VERSION 3.16)

set(IDF_TARGET "esp32s31")

# Public Okou API origin and OAuth client ID (public device client, never a secret).
if(NOT DEFINED OKOU_API_ORIGIN)
    if(DEFINED ENV{OKOU_API_ORIGIN} AND NOT "$ENV{OKOU_API_ORIGIN}" STREQUAL "")
        set(OKOU_API_ORIGIN "$ENV{OKOU_API_ORIGIN}")
    else()
        set(OKOU_API_ORIGIN "https://api.okou.ai")
    endif()
endif()
if(NOT DEFINED OKOU_OAUTH_CLIENT_ID)
    if(DEFINED ENV{OKOU_OAUTH_CLIENT_ID} AND NOT "$ENV{OKOU_OAUTH_CLIENT_ID}" STREQUAL "")
        set(OKOU_OAUTH_CLIENT_ID "$ENV{OKOU_OAUTH_CLIENT_ID}")
    else()
        set(OKOU_OAUTH_CLIENT_ID "wiB7Kvft2hb1eVZ9")
    endif()
endif()

# Fetch pinned esphub-sdk (eh_agent) and esp-mosaico-bsp unless provided via environment.
include(FetchContent)

if(DEFINED ENV{EH_AGENT_DIR} AND EXISTS "$ENV{EH_AGENT_DIR}/CMakeLists.txt")
    set(EH_AGENT_DIR "$ENV{EH_AGENT_DIR}")
else()
    set(sdk_version_file "${CMAKE_CURRENT_SOURCE_DIR}/sdk.version")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sdk_version_file}")
    file(STRINGS "${sdk_version_file}" sdk_tag LIMIT_COUNT 1)
    FetchContent_Populate(eh_agent
        GIT_REPOSITORY https://github.com/esphub-ai/esphub-sdk.git
        GIT_TAG "${sdk_tag}"
        GIT_SHALLOW TRUE
        SOURCE_DIR "${CMAKE_BINARY_DIR}/_deps/eh_agent")
    set(EH_AGENT_DIR "${CMAKE_BINARY_DIR}/_deps/eh_agent")
endif()

if(DEFINED ENV{MOSAICO_BSP_DIR} AND EXISTS "$ENV{MOSAICO_BSP_DIR}/components/esp-mosaico-bsp/CMakeLists.txt")
    set(MOSAICO_BSP_DIR "$ENV{MOSAICO_BSP_DIR}")
else()
    set(MOSAICO_BSP_DIR "${CMAKE_BINARY_DIR}/_deps/esp-mosaico-bsp")
    if(NOT EXISTS "${MOSAICO_BSP_DIR}/components/esp-mosaico-bsp/CMakeLists.txt")
        find_package(Git REQUIRED)
        execute_process(COMMAND "${GIT_EXECUTABLE}" init -q "${MOSAICO_BSP_DIR}" RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "Failed to init esp-mosaico-bsp directory")
        endif()
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${MOSAICO_BSP_DIR}" fetch -q --depth=1
                https://github.com/esp-mosaico/esp-mosaico-bsp.git
                dbb7509e1be19c35fd091e6a81ac52826a8c58d6
            RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "Failed to fetch esp-mosaico-bsp")
        endif()
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${MOSAICO_BSP_DIR}" checkout -q --detach FETCH_HEAD
            RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "Failed to checkout esp-mosaico-bsp")
        endif()
    endif()
endif()

list(APPEND EXTRA_COMPONENT_DIRS
    "${EH_AGENT_DIR}"
    "${MOSAICO_BSP_DIR}/components/esp-mosaico-bsp"
    "${CMAKE_CURRENT_SOURCE_DIR}/components")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

if(DEFINED ENV{OKOU_MOSAICO_VERSION} AND NOT "$ENV{OKOU_MOSAICO_VERSION}" STREQUAL "")
    set(PROJECT_VER "$ENV{OKOU_MOSAICO_VERSION}")
endif()

project(okou-mosaico)
