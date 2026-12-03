cmake_minimum_required(VERSION 3.20)
project(corpagames_onlinefix LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT DEFINED ARACHNEL_SDK_DIR)
    get_filename_component(ARACHNEL_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
endif()
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Network)
include(${ARACHNEL_SDK_DIR}/cmake/ArachnelPluginSdk.cmake)
arachnel_plugin_sdk_init(${ARACHNEL_SDK_DIR})
set(FREETP_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../freetp/src")
add_library(onlinefix_plugin SHARED
    src/onlinefix_plugin.cpp src/plugin_entry.cpp
    ${FREETP_SOURCE}/freetp_plugin.cpp
    ${FREETP_SOURCE}/archive_installer.cpp
    ${FREETP_SOURCE}/installer_runner.cpp
    ${FREETP_SOURCE}/linux_fix_launch.cpp)
target_sources(onlinefix_plugin PRIVATE ../common/src/catalog_process_cache.cpp)
target_include_directories(onlinefix_plugin PRIVATE ../common/src src ${FREETP_SOURCE})
target_link_libraries(onlinefix_plugin PRIVATE arachnel_plugin_sdk Qt6::Core Qt6::Network)
if(UNIX AND NOT APPLE)
    target_link_options(onlinefix_plugin PRIVATE "LINKER:-Bsymbolic")
endif()
set(BUNDLE "${CMAKE_CURRENT_BINARY_DIR}/plugin-bundle")
set(STAGE "${CMAKE_CURRENT_BINARY_DIR}/package/online-fix")
set_target_properties(onlinefix_plugin PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${BUNDLE}" RUNTIME_OUTPUT_DIRECTORY "${BUNDLE}")
arachnel_stage_plugin_bundle(onlinefix_plugin online-fix "${BUNDLE}")
add_custom_command(TARGET onlinefix_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${BUNDLE}/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/../common/tools" "${BUNDLE}/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../onlinefix/tools/catalog.py" "${BUNDLE}/tools/catalog.py")
file(GLOB _catalog_scripts CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/../common/tools/*.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/../onlinefix/tools/*.py")
set_property(TARGET onlinefix_plugin APPEND PROPERTY LINK_DEPENDS ${_catalog_scripts})
if(EXISTS "${ARACHNEL_SDK_DIR}/catalogs/online-fix.json")
    set_property(TARGET onlinefix_plugin APPEND PROPERTY LINK_DEPENDS "${ARACHNEL_SDK_DIR}/catalogs/online-fix.json")
    add_custom_command(TARGET onlinefix_plugin POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ARACHNEL_SDK_DIR}/catalogs/online-fix.json" "${BUNDLE}/games-arachnel.json")
endif()
add_custom_command(TARGET onlinefix_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/tools" "${BUNDLE}/tools"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${STAGE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${STAGE}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${BUNDLE}" "${STAGE}")
arachnel_package_plugin_arach(onlinefix_plugin online-fix "${STAGE}" "${CMAKE_CURRENT_BINARY_DIR}/dist/online-fix.arach")
include(CTest)
if(BUILD_TESTING)
    add_executable(plugin_smoke ../../tests/plugin_smoke.cpp)
    target_link_libraries(plugin_smoke PRIVATE arachnel_plugin_sdk Qt6::Core Qt6::Network)
    add_test(NAME plugin_smoke COMMAND plugin_smoke $<TARGET_FILE:onlinefix_plugin> "${BUNDLE}")
endif()
if(BUILD_TESTING)
    add_executable(runtime_selection ../../tests/runtime_selection.cpp)
    target_link_libraries(runtime_selection PRIVATE arachnel_plugin_sdk Qt6::Core)
    add_test(NAME runtime_selection COMMAND runtime_selection)
endif()
if(BUILD_TESTING)
    add_executable(onlinefix_config ../../tests/onlinefix_config.cpp)
    target_link_libraries(onlinefix_config PRIVATE arachnel_plugin_sdk Qt6::Core)
    add_test(NAME onlinefix_config COMMAND onlinefix_config)
endif()
if(BUILD_TESTING)
    add_executable(catalog_offers ../../tests/catalog_offers.cpp)
    target_link_libraries(catalog_offers PRIVATE arachnel_plugin_sdk Qt6::Core)
    add_test(NAME catalog_offers COMMAND catalog_offers)
endif()

if(BUILD_TESTING)
    add_executable(catalog_updates ../../tests/catalog_updates.cpp)
    target_link_libraries(catalog_updates PRIVATE arachnel_plugin_sdk Qt6::Core)
    add_test(NAME catalog_updates COMMAND catalog_updates)
endif()

if(BUILD_TESTING)
    add_executable(catalog_presentation ../../tests/catalog_presentation.cpp
        ${ARACHNEL_SDK_DIR}/src/core/catalog/catalog_model.cpp
        ${ARACHNEL_SDK_DIR}/src/core/catalog/catalog_filter_service.cpp
        ${ARACHNEL_SDK_DIR}/src/core/catalog/catalog_search_utils.cpp)
    set_target_properties(catalog_presentation PROPERTIES AUTOMOC ON)
    target_include_directories(catalog_presentation PRIVATE ${ARACHNEL_SDK_DIR}/src/app)
    target_link_libraries(catalog_presentation PRIVATE arachnel_plugin_sdk Qt6::Core Qt6::Concurrent)
    add_test(NAME catalog_presentation COMMAND catalog_presentation)
endif()
