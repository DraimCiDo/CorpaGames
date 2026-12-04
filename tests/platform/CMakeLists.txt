cmake_minimum_required(VERSION 3.20)
project(CorpaGamesPlatformChecks LANGUAGES CXX)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Network Test)
qt_standard_project_setup()
enable_testing()

set(core "${CMAKE_CURRENT_SOURCE_DIR}/../../src/core")
qt_add_executable(library_platform_identity_test
    library_platform_identity_test.cpp
    "${core}/catalog/catalog_genre_normalize.cpp"
    "${core}/catalog/catalog_types.cpp"
    "${core}/install/install_kind.cpp"
    "${core}/library/library_model.cpp"
    "${core}/library/library_platform_identity.cpp"
    "${core}/library/library_store.cpp"
)
target_compile_features(library_platform_identity_test PRIVATE cxx_std_20)
target_include_directories(library_platform_identity_test PRIVATE "${core}/catalog" "${core}/install" "${core}/library")
target_link_libraries(library_platform_identity_test PRIVATE Qt6::Core Qt6::Network Qt6::Test)
add_test(NAME library_platform_identity COMMAND library_platform_identity_test)
