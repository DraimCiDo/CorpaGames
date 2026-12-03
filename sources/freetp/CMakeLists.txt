cmake_minimum_required(VERSION 3.20)
project(arachnel_plugin_freetp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT DEFINED ARACHNEL_SDK_DIR)
    if(DEFINED ENV{ARACHNEL_SDK_DIR})
        set(ARACHNEL_SDK_DIR "$ENV{ARACHNEL_SDK_DIR}")
    else()
        set(ARACHNEL_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
    endif()
endif()
cmake_path(ABSOLUTE_PATH ARACHNEL_SDK_DIR NORMALIZE)

find_package(Qt6 REQUIRED COMPONENTS Core Network)

include(${ARACHNEL_SDK_DIR}/cmake/ArachnelPluginSdk.cmake)
arachnel_plugin_sdk_init(${ARACHNEL_SDK_DIR})

# ProtonManager is QObject; plugin SDK clone may not AUTOMOC it. windows_runner needs the vtable.
set_target_properties(arachnel_plugin_sdk PROPERTIES AUTOMOC ON)
target_sources(arachnel_plugin_sdk PRIVATE
    "${ARACHNEL_SDK_DIR}/src/core/runtime/proton_manager.h"
    "${ARACHNEL_SDK_DIR}/src/core/runtime/proton_manager_download.cpp")

# Catalog lives in freetp-hydra-link; plugin.json catalogUrl is the runtime source of truth.
# Optional offline snapshot for .arach bundles: -DFREETP_BUNDLE_CATALOG=ON
option(FREETP_BUNDLE_CATALOG "Download games-arachnel.json into the plugin bundle" OFF)
set(FREETP_CATALOG "${CMAKE_CURRENT_SOURCE_DIR}/games-arachnel.json")
set(FREETP_CATALOG_URL
    "https://gitlab.com/BadKiko/freetp-hydra-link/-/raw/main/games-arachnel.json?ref_type=heads")

if(FREETP_BUNDLE_CATALOG)
    message(STATUS "freetp: fetching games-arachnel.json from freetp-hydra-link ...")
    file(DOWNLOAD "${FREETP_CATALOG_URL}" "${FREETP_CATALOG}" STATUS _dl_status TIMEOUT 180)
    list(GET _dl_status 0 _dl_code)
    if(NOT _dl_code EQUAL 0)
        message(WARNING
            "freetp: could not download games-arachnel.json (plugin still works via catalogUrl)")
    endif()
else()
    message(STATUS "freetp: catalog fetched at runtime from plugin.json catalogUrl (5 min cache)")
endif()

add_library(freetp_plugin SHARED
    src/freetp_plugin.cpp
    src/archive_installer.cpp
    src/installer_runner.cpp
    src/linux_fix_launch.cpp
    src/plugin_entry.cpp
)

target_sources(freetp_plugin PRIVATE ../common/src/catalog_process_cache.cpp)
target_include_directories(freetp_plugin PRIVATE ../common/src src)
# start-group: Linux ar is single-pass; windows_runner needs ProtonManager from the same .a
if(UNIX AND NOT APPLE)
    target_link_libraries(freetp_plugin PRIVATE
        "-Wl,--start-group" arachnel_plugin_sdk "-Wl,--end-group"
        Qt6::Core Qt6::Network)
else()
    target_link_libraries(freetp_plugin PRIVATE arachnel_plugin_sdk Qt6::Core Qt6::Network)
endif()

# Prefer this DSO's CatalogEntry special members over host interposition (Linux).
option(CORPAGAMES_BUNDLE_PLUGIN_RUNTIME "Bundle plugin shared dependencies using patchelf" OFF)
if(UNIX AND NOT APPLE)
    target_link_options(freetp_plugin PRIVATE "LINKER:-Bsymbolic")
    if(CORPAGAMES_BUNDLE_PLUGIN_RUNTIME)
    add_custom_command(TARGET freetp_plugin POST_BUILD
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/ci/linux-runtime-bundle.sh"
                "$<TARGET_FILE:freetp_plugin>"
        COMMENT "Bundle Linux runtime deps and set RUNPATH=\$ORIGIN"
        VERBATIM)
    endif()
endif()

set_target_properties(freetp_plugin PROPERTIES
    OUTPUT_NAME "freetp_plugin"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugin-bundle"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugin-bundle"
)
if(MINGW)
    set_target_properties(freetp_plugin PROPERTIES PREFIX "")
elseif(MSVC)
    # Visual Studio appends Release/Debug under RUNTIME_OUTPUT_DIRECTORY otherwise.
    foreach(_cfg IN ITEMS Release RelWithDebInfo Debug MinSizeRel)
        set_target_properties(freetp_plugin PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY_${_cfg} "${CMAKE_CURRENT_BINARY_DIR}/plugin-bundle"
            LIBRARY_OUTPUT_DIRECTORY_${_cfg} "${CMAKE_CURRENT_BINARY_DIR}/plugin-bundle"
        )
    endforeach()
endif()

set(_PLUGIN_BUNDLE_DIR "${CMAKE_CURRENT_BINARY_DIR}/plugin-bundle")
set(_FREETP_ARACH "${CMAKE_CURRENT_BINARY_DIR}/dist/freetp.arach")
set(_FREETP_ARACH_STAGING "${CMAKE_CURRENT_BINARY_DIR}/_staging_freetp_arach/freetp")

arachnel_stage_plugin_bundle(freetp_plugin freetp "${_PLUGIN_BUNDLE_DIR}")
add_custom_command(TARGET freetp_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_PLUGIN_BUNDLE_DIR}/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/../common/tools" "${_PLUGIN_BUNDLE_DIR}/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../onlinefix/tools/catalog.py" "${_PLUGIN_BUNDLE_DIR}/tools/catalog.py")
file(GLOB _catalog_scripts CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/../common/tools/*.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/../onlinefix/tools/*.py")
set_property(TARGET freetp_plugin APPEND PROPERTY LINK_DEPENDS ${_catalog_scripts})
if(EXISTS "${ARACHNEL_SDK_DIR}/catalogs/freetp.json")
    set_property(TARGET freetp_plugin APPEND PROPERTY LINK_DEPENDS "${ARACHNEL_SDK_DIR}/catalogs/freetp.json")
    add_custom_command(TARGET freetp_plugin POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ARACHNEL_SDK_DIR}/catalogs/freetp.json" "${_PLUGIN_BUNDLE_DIR}/games-arachnel.json")
endif()

add_custom_command(TARGET freetp_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/_staging_freetp_arach"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_FREETP_ARACH_STAGING}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${_PLUGIN_BUNDLE_DIR}" "${_FREETP_ARACH_STAGING}"
    COMMENT "Stage freetp .arach payload"
)

arachnel_package_plugin_arach(freetp_plugin freetp "${_FREETP_ARACH_STAGING}" "${_FREETP_ARACH}")

add_custom_target(freetp_arach ALL DEPENDS freetp_plugin)
