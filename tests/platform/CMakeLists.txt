cmake_minimum_required(VERSION 3.20)
project(CorpaGamesPlatformChecks LANGUAGES CXX)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Concurrent Network Sql Test WebSockets)
qt_standard_project_setup()
enable_testing()

set(core "${CMAKE_CURRENT_SOURCE_DIR}/../../src/core")
qt_add_executable(library_platform_identity_test
    library_platform_identity_test.cpp
    "${core}/catalog/catalog_genre_normalize.cpp"
    "${core}/catalog/catalog_types.cpp"
    "${core}/install/install_kind.cpp"
    "${core}/jobs/job_store.cpp"
    "${core}/library/library_maintenance_service.cpp"
    "${core}/library/library_model.cpp"
    "${core}/library/library_collections.cpp"
    "${core}/library/library_platform_identity.cpp"
    "${core}/platform/steam_achievement_catalog.cpp"
    "${core}/platform/local_achievements.cpp"
    "${core}/library/library_store.cpp"
)
target_compile_features(library_platform_identity_test PRIVATE cxx_std_20)
target_include_directories(library_platform_identity_test PRIVATE
    "${core}/catalog" "${core}/install" "${core}/jobs" "${core}/library" "${core}/platform")
target_link_libraries(library_platform_identity_test PRIVATE Qt6::Core Qt6::Network Qt6::Test)
add_test(NAME library_platform_identity COMMAND library_platform_identity_test)

qt_add_executable(download_completion_outbox_test
    download_completion_outbox_test.cpp
    "${core}/jobs/download_completion_outbox.cpp"
    "${core}/jobs/job_store.cpp"
)
target_compile_features(download_completion_outbox_test PRIVATE cxx_std_20)
target_include_directories(download_completion_outbox_test PRIVATE "${core}/jobs")
target_link_libraries(download_completion_outbox_test PRIVATE Qt6::Core Qt6::Sql Qt6::Test)
add_test(NAME download_completion_outbox COMMAND download_completion_outbox_test)

qt_add_executable(http_download_session_test
    http_download_session_test.cpp
    "${core}/jobs/job_store.cpp"
    "${core}/jobs/http_download_session.cpp"
    "${core}/catalog/catalog_parser.cpp"
    "${core}/catalog/catalog_types.cpp"
    "${core}/catalog/catalog_genre_normalize.cpp"
    "${core}/install/install_analysis.cpp"
    "${core}/install/install_heuristics.cpp"
    "${core}/install/install_kind.cpp"
    "${core}/plugins/plugin_catalog_json.cpp"
)
target_compile_features(http_download_session_test PRIVATE cxx_std_20)
target_include_directories(http_download_session_test PRIVATE "${core}/catalog" "${core}/install" "${core}/jobs" "${core}/plugins")
target_link_libraries(http_download_session_test PRIVATE Qt6::Core Qt6::Concurrent Qt6::Network Qt6::Test)
add_test(NAME http_download_session COMMAND http_download_session_test)

qt_add_executable(platform_account_test
    platform_account_test.cpp
    "${core}/platform/platform_account.cpp"
    "${core}/platform/platform_account_data.cpp"
    "${core}/platform/platform_account_profile.cpp"
    "${core}/platform/cloud_save_resolution.cpp"
    "${core}/social/platform_friends.cpp"
    "${core}/social/platform_lobbies.cpp"
    "${core}/social/lobby_installation.cpp"
    "${core}/social/platform_chat.cpp"
    "${core}/library/play_time_store.cpp"
    "${core}/jobs/download_completion_outbox.cpp"
)
target_compile_features(platform_account_test PRIVATE cxx_std_20)
target_include_directories(platform_account_test PRIVATE "${core}/jobs" "${core}/platform" "${core}/library" "${core}/launch" "${core}/social")
target_link_libraries(platform_account_test PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql Qt6::Test Qt6::WebSockets Qt6::Concurrent)
add_test(NAME platform_account COMMAND platform_account_test)

qt_add_executable(play_time_test
    play_time_test.cpp
    "${core}/launch/play_process.cpp"
    "${core}/launch/play_time_session.cpp"
    "${core}/launch/process_tracker.cpp"
    "${core}/launch/wine_error_probe.cpp"
    "${core}/library/play_time_store.cpp"
)
target_compile_features(play_time_test PRIVATE cxx_std_20)
target_include_directories(play_time_test PRIVATE "${core}/launch" "${core}/library")
target_link_libraries(play_time_test PRIVATE Qt6::Core Qt6::Sql Qt6::Test)
if(WIN32)
    target_link_libraries(play_time_test PRIVATE user32)
endif()
add_test(NAME play_time COMMAND play_time_test)

qt_add_executable(cloud_save_profile_test
    cloud_save_profile_test.cpp
    "${core}/platform/cloud_save_profile.cpp"
    "${core}/platform/cloud_save_snapshot.cpp"
    "${core}/platform/cloud_save_restore.cpp"
)
target_compile_features(cloud_save_profile_test PRIVATE cxx_std_20)
target_include_directories(cloud_save_profile_test PRIVATE "${core}/platform")
target_link_libraries(cloud_save_profile_test PRIVATE Qt6::Core Qt6::Test)
add_test(NAME cloud_save_profile COMMAND cloud_save_profile_test)
