# Patch QmlMaterial: on WIN32 it forces STATIC, which breaks MinGW plugin linking.
# Drop OPTIMIZED shaders (spirv-opt / Vulkan SDK) and PkgConfig REQUIRED
# (QmlMaterial never calls pkg_check_modules; local Qt kits have no pkg-config).
cmake_minimum_required(VERSION 3.20)
if(NOT DEFINED SRC)
    message(FATAL_ERROR "SRC not set")
endif()
file(READ "${SRC}/CMakeLists.txt" _content)
string(REPLACE
    "    set(QML_MATERIAL_BUILD_TYPE STATIC)"
    "    set(QML_MATERIAL_BUILD_TYPE SHARED)"
    _content "${_content}")
string(REPLACE
    "set(SHADER_OPT BATCHABLE OPTIMIZED)"
    "set(SHADER_OPT BATCHABLE)"
    _content "${_content}")
if(WIN32)
    string(REGEX REPLACE "find_package\\(PkgConfig REQUIRED\\)[^\n]*\n" "" _content "${_content}")
endif()
file(WRITE "${SRC}/CMakeLists.txt" "${_content}")

# GCC 11 on the portable Linux baseline has no <format> implementation.
file(READ "${SRC}/src/util/qml_util.cpp" _util)
string(REPLACE "#include <format>" "#include <string>" _util "${_util}")
string(REPLACE [=[return std::format("    {}\n{}",
                                   type_str(cur).toStdString(),
                                   format_parent(cur.property("parent"), level + 1));]=]
    [=[return std::string("    ") + type_str(cur).toStdString() + "\n"
                    + format_parent(cur.property("parent"), level + 1);]=]
    _util "${_util}")
string(REPLACE [=[qCDebug(qml_material_logcat()) << std::format(
        "{}\n{}", type_str(obj).toStdString(), format_parent(obj.property("parent"), 1));]=]
    [=[qCDebug(qml_material_logcat()) << (type_str(obj).toStdString() + "\n"
        + format_parent(obj.property("parent"), 1));]=]
    _util "${_util}")
if(_util MATCHES "std::format")
    message(FATAL_ERROR "Unsupported QmlMaterial formatting code")
endif()
file(WRITE "${SRC}/src/util/qml_util.cpp" "${_util}")
