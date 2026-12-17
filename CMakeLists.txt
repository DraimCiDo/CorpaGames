cmake_minimum_required(VERSION 3.20)
project(arachnel LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(DEFINED ENV{ARACHNEL_VERSION} AND NOT "$ENV{ARACHNEL_VERSION}" STREQUAL "")
    set(ARACHNEL_VERSION "$ENV{ARACHNEL_VERSION}" CACHE STRING "Application version" FORCE)
elseif(NOT DEFINED ARACHNEL_VERSION)
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" _corpagames_version LIMIT_COUNT 1)
    set(ARACHNEL_VERSION "${_corpagames_version}" CACHE STRING "Application version")
endif()
message(STATUS "CorpaGames version: ${ARACHNEL_VERSION}")

option(ARACHNEL_FAST_BUILD "Faster dev builds: skip QML cachegen" ON)
if(WIN32)
    option(ARACHNEL_LIBTORRENT_SHARED "Build libtorrent as DLL (much faster incremental links)" ON)
else()
    option(ARACHNEL_LIBTORRENT_SHARED "Build libtorrent as shared library" OFF)
endif()

set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Network
    Sql
    Qml
    Quick
    QuickControls2
    ShaderTools
    Concurrent
    Multimedia
    WebSockets
)
if(NOT WIN32)
    find_package(Qt6 REQUIRED COMPONENTS Widgets)
endif()
if(UNIX AND NOT APPLE AND NOT ANDROID)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()

qt_standard_project_setup(REQUIRES 6.8)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/ArachnelLibtorrent.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/ArachnelTranslations.cmake)

include(FetchContent)
# Pin QmlMaterial: floating `main` pulled Qcm.Material.Layouts (Jul 2026) without
# packaging the layouts plugin DLL into Setup/AppImage → QML fail on startup.
# 7bb1dcd is the last known-good revision used by v0.1.30b-era builds.
FetchContent_Declare(
    qml_material
    GIT_REPOSITORY https://github.com/hypengw/QmlMaterial.git
    GIT_TAG 7bb1dcd008a941909df958e92be5212764a857f6
    GIT_SHALLOW FALSE
    EXCLUDE_FROM_ALL
    PATCH_COMMAND ${CMAKE_COMMAND} -DSRC=<SOURCE_DIR> -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patch-qml-material-win.cmake
)
# PATCH_COMMAND only runs on first fetch; re-apply when the tree is already populated.
FetchContent_GetProperties(qml_material)
if(qml_material_POPULATED)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -DSRC=${qml_material_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patch-qml-material-win.cmake
        COMMAND_ERROR_IS_FATAL ANY
    )
endif()
FetchContent_MakeAvailable(qml_material)

if(WIN32 AND EXISTS "${qml_material_SOURCE_DIR}/CMakeLists.txt")
    file(READ "${qml_material_SOURCE_DIR}/CMakeLists.txt" _qm_cmake)
    if(_qm_cmake MATCHES "SHADER_OPT BATCHABLE OPTIMIZED")
        string(REPLACE
            "set(SHADER_OPT BATCHABLE OPTIMIZED)"
            "set(SHADER_OPT BATCHABLE)"
            _qm_cmake "${_qm_cmake}")
        file(WRITE "${qml_material_SOURCE_DIR}/CMakeLists.txt" "${_qm_cmake}")
        message(STATUS "QmlMaterial: disabled shader OPTIMIZED (spirv-opt / Vulkan SDK not required)")
    endif()
endif()

# QmlMaterial icon fonts are Git LFS objects — pull before qml_material compiles qrc.
set(_QM_FONT "${qml_material_SOURCE_DIR}/assets/MaterialSymbolsRounded.wght_400.opsz_24.fill_0.woff2")
if(EXISTS "${_QM_FONT}")
    file(READ "${_QM_FONT}" _QM_FONT_HEAD LIMIT 40)
    if(_QM_FONT_HEAD MATCHES "^version https://git-lfs")
        find_program(GIT_LFS_EXECUTABLE git-lfs)
        if(GIT_LFS_EXECUTABLE)
            execute_process(
                COMMAND ${GIT_LFS_EXECUTABLE} pull
                WORKING_DIRECTORY "${qml_material_SOURCE_DIR}"
                RESULT_VARIABLE _QM_LFS_RESULT
            )
            if(NOT _QM_LFS_RESULT EQUAL 0)
                message(WARNING "git lfs pull failed for QmlMaterial fonts; icons may be missing")
            endif()
        else()
            message(WARNING "git-lfs not found; Material icon fonts may be missing")
        endif()
    endif()
endif()
unset(_QM_FONT)
unset(_QM_FONT_HEAD)
unset(_QM_LFS_RESULT)

set(CMAKE_AUTOMOC ON)

include(${CMAKE_CURRENT_SOURCE_DIR}/src/CMakeLists.txt)

qt_add_executable(arachnel_app
    ${ARACHNEL_APP_SOURCES}
)

set(CORPAGAMES_DEFAULT_API_URL "$ENV{CORPAGAMES_DEFAULT_API_URL}" CACHE STRING
    "HTTPS origin of the CorpaGames website and API")
if(NOT CORPAGAMES_DEFAULT_API_URL STREQUAL "" AND
   NOT CORPAGAMES_DEFAULT_API_URL MATCHES "^https://[a-zA-Z0-9.-]+(:[0-9]+)?/?$")
    message(FATAL_ERROR "CORPAGAMES_DEFAULT_API_URL must be an HTTPS origin")
endif()
target_compile_definitions(arachnel_app PRIVATE
    CORPAGAMES_DEFAULT_API_URL="${CORPAGAMES_DEFAULT_API_URL}")

set(CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY "$ENV{CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY}" CACHE STRING
    "Unpadded base64url Ed25519 public key for cloud save profiles")
if(NOT CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY STREQUAL "")
    string(LENGTH "${CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY}" _save_key_length)
    if(NOT _save_key_length EQUAL 43 OR NOT CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY MATCHES "^[A-Za-z0-9_-]+$")
        message(FATAL_ERROR "CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY must encode 32 bytes as unpadded base64url")
    endif()
endif()
set_source_files_properties(src/core/facade/core_cloud_saves.cpp PROPERTIES
    COMPILE_DEFINITIONS "CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY=\"${CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY}\"")

if(WIN32)
    set_target_properties(arachnel_app PROPERTIES WIN32_EXECUTABLE TRUE)

    set(_arachnel_icon_ico "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/arachnel.ico")
    if(EXISTS "${_arachnel_icon_ico}")
        set(_arachnel_icon_rc "${CMAKE_CURRENT_BINARY_DIR}/arachnel_app_icon.rc")
        file(WRITE "${_arachnel_icon_rc}" "IDI_ICON1 ICON \"${_arachnel_icon_ico}\"\n")
        target_sources(arachnel_app PRIVATE "${_arachnel_icon_rc}")
    endif()
endif()

qt_add_resources(arachnel_app "arachnel_app_icons"
    PREFIX "/icons"
    FILES
        resources/icons/png/16.png
        resources/icons/png/24.png
        resources/icons/png/32.png
        resources/icons/png/48.png
        resources/icons/png/64.png
        resources/icons/png/128.png
        resources/icons/png/256.png
        resources/icons/png/512.png
)

# MinGW i686 runtime for Steamless.CLI.exe under Wine Mono (Linux only at runtime).
qt_add_resources(arachnel_app "arachnel_steamless"
    PREFIX "/steamless"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources/steamless"
    FILES
        resources/steamless/libgcc_s_dw2-1.dll
        resources/steamless/libwinpthread-1.dll
)

file(GLOB_RECURSE ARACHNEL_QML_FILES CONFIGURE_DEPENDS
     RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
     "${CMAKE_CURRENT_SOURCE_DIR}/qml/*.qml")

set_source_files_properties(
    qml/app/ProfileAppearance.qml
    qml/theme/Appearance.qml
    qml/theme/AppMotion.qml
    qml/theme/AccentColors.qml
    qml/i18n/Messages.qml
    PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

set(_arachnel_qml_module_args
    URI arachnel
    QML_FILES
        ${ARACHNEL_QML_FILES}
    DEPENDENCIES
        Qcm.Material
        QtQuick.Effects
)
if(ARACHNEL_FAST_BUILD)
    list(APPEND _arachnel_qml_module_args NO_CACHEGEN)
endif()

qt_add_qml_module(arachnel_app ${_arachnel_qml_module_args})

# Qt adds the source root, where VERSION shadows <version> on Windows.
get_target_property(_arachnel_qml_includes arachnel_app INCLUDE_DIRECTORIES)
list(REMOVE_ITEM _arachnel_qml_includes "${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET arachnel_app PROPERTY INCLUDE_DIRECTORIES "${_arachnel_qml_includes}")

arachnel_setup_translations(arachnel_app)

add_dependencies(arachnel_app qml_materialplugin)

target_compile_definitions(arachnel_app PRIVATE
    "QT_QML_MATERIAL_IMPORT_PATH=\"qml_modules\""
    "ARACHNEL_VERSION=\"${ARACHNEL_VERSION}\""
)

target_include_directories(arachnel_app PRIVATE ${ARACHNEL_CORE_INCLUDE_DIRS})

target_link_libraries(arachnel_app
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Network
        Qt6::WebSockets
        Qt6::Sql
        Qt6::Concurrent
        Qt6::Qml
        Qt6::Quick
        qml_material::qml_material
)

qt_import_qml_plugins(arachnel_app)

arachnel_setup_libtorrent(arachnel_app)

if(WIN32)
    target_link_libraries(arachnel_app PRIVATE ole32 shell32 dbghelp user32)
else()
    target_link_libraries(arachnel_app PRIVATE Qt6::Widgets)
    target_link_options(arachnel_app PRIVATE -rdynamic)
    find_package(X11)
    if(X11_FOUND)
        target_compile_definitions(arachnel_app PRIVATE ARACHNEL_HAVE_X11=1)
        target_link_libraries(arachnel_app PRIVATE X11::X11)
    endif()
endif()

include(CTest)
option(CORPAGAMES_BUILD_SOURCES "Build the bundled game source plugins" ON)
if(CORPAGAMES_BUILD_SOURCES)
    set(ARACHNEL_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    add_subdirectory(sources/freetp)
    add_subdirectory(sources/onlinefix)
    add_subdirectory(sources/igruha)
    add_custom_target(corpagames_source_bundles
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_BINARY_DIR}/sources/freetp/plugin-bundle" "${CMAKE_BINARY_DIR}/plugins/freetp"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_BINARY_DIR}/sources/onlinefix/plugin-bundle" "${CMAKE_BINARY_DIR}/plugins/online-fix"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_BINARY_DIR}/sources/igruha/plugin-bundle" "${CMAKE_BINARY_DIR}/plugins/igruha"
        DEPENDS freetp_plugin onlinefix_plugin igruha_plugin)
    add_dependencies(arachnel_app corpagames_source_bundles)
endif()
