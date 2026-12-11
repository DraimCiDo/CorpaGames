cmake_minimum_required(VERSION 3.20)
project(corpagames_igruha LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT DEFINED ARACHNEL_SDK_DIR)
    get_filename_component(ARACHNEL_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
endif()
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Network)
include(${ARACHNEL_SDK_DIR}/cmake/ArachnelPluginSdk.cmake)
arachnel_plugin_sdk_init(${ARACHNEL_SDK_DIR})
set(FREETP_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../freetp/src")
add_library(igruha_plugin SHARED
    src/igruha_plugin.cpp src/plugin_entry.cpp
    ${FREETP_SOURCE}/freetp_plugin.cpp
    ${FREETP_SOURCE}/archive_installer.cpp
    ${FREETP_SOURCE}/installer_runner.cpp
    ${FREETP_SOURCE}/linux_fix_launch.cpp)
target_sources(igruha_plugin PRIVATE ../common/src/catalog_process_cache.cpp)
target_include_directories(igruha_plugin PRIVATE ../common/src src ${FREETP_SOURCE})
target_link_libraries(igruha_plugin PRIVATE arachnel_plugin_sdk Qt6::Core Qt6::Network)
if(UNIX AND NOT APPLE)
    target_link_options(igruha_plugin PRIVATE "LINKER:-Bsymbolic")
endif()
set(BUNDLE "${CMAKE_CURRENT_BINARY_DIR}/plugin-bundle")
set(STAGE "${CMAKE_CURRENT_BINARY_DIR}/package/igruha")
set_target_properties(igruha_plugin PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${BUNDLE}" RUNTIME_OUTPUT_DIRECTORY "${BUNDLE}")
arachnel_stage_plugin_bundle(igruha_plugin igruha "${BUNDLE}")
add_custom_command(TARGET igruha_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${BUNDLE}/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/../common/tools" "${BUNDLE}/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../onlinefix/tools/catalog.py" "${BUNDLE}/tools/catalog.py")
file(GLOB _catalog_scripts CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/../common/tools/*.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/../onlinefix/tools/*.py")
set_property(TARGET igruha_plugin APPEND PROPERTY LINK_DEPENDS ${_catalog_scripts})
if(EXISTS "${ARACHNEL_SDK_DIR}/catalogs/igruha.json")
    set_property(TARGET igruha_plugin APPEND PROPERTY LINK_DEPENDS "${ARACHNEL_SDK_DIR}/catalogs/igruha.json")
    add_custom_command(TARGET igruha_plugin POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ARACHNEL_SDK_DIR}/catalogs/igruha.json" "${BUNDLE}/games-arachnel.json")
endif()
add_custom_command(TARGET igruha_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${STAGE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${STAGE}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${BUNDLE}" "${STAGE}")
arachnel_package_plugin_arach(igruha_plugin igruha "${STAGE}" "${CMAKE_CURRENT_BINARY_DIR}/dist/igruha.arach")
include(CTest)
if(BUILD_TESTING)
    add_executable(igruha_smoke ../../tests/igruha_smoke.cpp
        ${FREETP_SOURCE}/archive_installer.cpp
        ${FREETP_SOURCE}/installer_runner.cpp)
    target_sources(igruha_smoke PRIVATE
        "${ARACHNEL_SDK_DIR}/src/core/jobs/http_download_session.cpp"
        "${ARACHNEL_SDK_DIR}/src/core/jobs/http_download_session.h")
    set_target_properties(igruha_smoke PROPERTIES AUTOMOC ON)
    target_include_directories(igruha_smoke PRIVATE ${FREETP_SOURCE} "${ARACHNEL_SDK_DIR}/src/core/jobs")
    target_link_libraries(igruha_smoke PRIVATE arachnel_plugin_sdk Qt6::Core Qt6::Network)
    set(IGRUHA_TEST_ARGS $<TARGET_FILE:igruha_plugin> "${ARACHNEL_SDK_DIR}/tests/fixtures/portable.iso")
    if(WIN32)
        add_executable(inno_install_fixture ../../tests/inno_install_fixture.cpp)
        target_link_libraries(inno_install_fixture PRIVATE Qt6::Core)
        list(APPEND IGRUHA_TEST_ARGS $<TARGET_FILE:inno_install_fixture>)
    endif()
    add_test(NAME igruha_smoke COMMAND igruha_smoke ${IGRUHA_TEST_ARGS})
endif()
