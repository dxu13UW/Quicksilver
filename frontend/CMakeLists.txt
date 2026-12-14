cmake_minimum_required(VERSION 3.21)

# The product version lives in the repo-root VERSION file (CLAUDE.md "Versioning").
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" QS_VERSION_FILE)
string(STRIP "${QS_VERSION_FILE}" QS_VERSION_FILE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION")
project(Quicksilver VERSION ${QS_VERSION_FILE} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Network WebSockets Widgets Test)
qt_standard_project_setup()

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
  # Exploit mitigations for the shipped exe (SECURITY_REVIEW #13): Control
  # Flow Guard and CET shadow-stack compatibility, Release only.
  add_compile_options($<$<CONFIG:Release>:/guard:cf>)
  add_link_options($<$<CONFIG:Release>:/guard:cf> $<$<CONFIG:Release>:/CETCOMPAT>)
endif()

# --- Core library: protocol, backend process, connection policy, dashboard
# models, price-check capture logic (no widgets; QtGui for colours in item
# models, the cursor and key names) ---
set(QS_PLATFORM_SOURCES)
if(WIN32)
  list(APPEND QS_PLATFORM_SOURCES src/platform/process_job_win.cpp src/platform/child_stdin_win.cpp
    src/platform/game_input_win.cpp src/platform/overlay_native_win.cpp
    src/platform/installer_launch_win.cpp)
else()
  list(APPEND QS_PLATFORM_SOURCES src/platform/process_job_stub.cpp src/platform/child_stdin_stub.cpp
    src/platform/game_input_stub.cpp src/platform/overlay_native_stub.cpp
    src/platform/installer_launch_stub.cpp)
endif()

add_library(quicksilver_core STATIC
  src/core/app_log.cpp
  src/core/app_log.h
  src/core/backend_connection.cpp
  src/core/backend_connection.h
  src/core/backend_locator.cpp
  src/core/backend_locator.h
  src/core/backend_process.cpp
  src/core/backend_process.h
  src/core/capture_controller.cpp
  src/core/capture_controller.h
  src/core/capture_logic.cpp
  src/core/capture_logic.h
  src/core/chat_shortcuts.cpp
  src/core/chat_shortcuts.h
  src/core/client_config.cpp
  src/core/client_config.h
  src/core/currency_icons.cpp
  src/core/currency_icons.h
  src/core/dashboard.cpp
  src/core/dashboard.h
  src/core/dashboard_format.cpp
  src/core/dashboard_format.h
  src/core/health_model.cpp
  src/core/game_port.h
  src/core/game_status.cpp
  src/core/game_status.h
  src/core/health_model.h
  src/core/league_controller.cpp
  src/core/league_controller.h
  src/core/map_profit.cpp
  src/core/map_profit.h
  src/core/map_profit_store.cpp
  src/core/map_profit_store.h
  src/core/overlay_geometry.cpp
  src/core/overlay_geometry.h
  src/core/price_check.cpp
  src/core/price_check.h
  src/core/price_history_model.cpp
  src/core/price_history_model.h
  src/core/price_result.cpp
  src/core/price_result.h
  src/core/protocol_client.cpp
  src/core/protocol_client.h
  src/core/protocol_codec.cpp
  src/core/protocol_codec.h
  src/core/rates_feed.cpp
  src/core/rates_feed.h
  src/core/build_controller.cpp
  src/core/build_controller.h
  src/core/build_data.cpp
  src/core/build_data.h
  src/core/rates_model.cpp
  src/core/rates_model.h
  src/core/single_instance.cpp
  src/core/single_instance.h
  src/core/updates.cpp
  src/core/updates.h
  src/platform/child_stdin.h
  src/platform/game_input.h
  src/platform/installer_launch.h
  src/platform/overlay_native.h
  src/platform/process_job.h
  ${QS_PLATFORM_SOURCES}
)
target_include_directories(quicksilver_core PUBLIC src)
target_link_libraries(quicksilver_core PUBLIC Qt6::Core Qt6::Gui Qt6::Network Qt6::WebSockets)
if(WIN32)
  # RegisterHotKey, SendInput, clipboard, SetWinEventHook (platform/game_input_win.cpp).
  target_link_libraries(quicksilver_core PUBLIC user32)
  # ShellExecuteExW for the update installer (platform/installer_launch_win.cpp).
  target_link_libraries(quicksilver_core PUBLIC shell32)
endif()
target_compile_definitions(quicksilver_core PUBLIC
  QS_CLIENT_VERSION="${PROJECT_VERSION}"
  # Development builds only (every config except Release; SECURITY_REVIEW #3):
  # the backend locator's environment overrides and dev lookup, and the
  # source dir as a fallback for finding backend/. A Release exe only runs
  # the bundled <app>ackend release and doesn't embed the build path.
  $<$<NOT:$<CONFIG:Release>>:QS_DEV_BACKEND>
  $<$<NOT:$<CONFIG:Release>>:QS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}">
)

# --- Widgets (a library so widget tests can link it) ---
add_library(quicksilver_ui STATIC
  src/ui/command_center_window.cpp
  src/ui/command_center_window.h
  src/ui/currency_text.cpp
  src/ui/currency_text.h
  src/ui/health_panel.cpp
  src/ui/health_panel.h
  src/ui/league_selector.cpp
  src/ui/league_selector.h
  src/ui/map_profit_panel.cpp
  src/ui/map_profit_panel.h
  src/ui/overlay_window.cpp
  src/ui/overlay_window.h
  src/ui/price_check_overlay.cpp
  src/ui/price_check_overlay.h
  src/ui/price_history_panel.cpp
  src/ui/price_history_panel.h
  src/ui/rates_panel.cpp
  src/ui/rates_panel.h
  src/ui/shortcuts_panel.cpp
  src/ui/shortcuts_panel.h
  src/ui/build_panel.cpp
  src/ui/build_panel.h
  src/ui/icon_magnifier.cpp
  src/ui/icon_magnifier.h
  src/ui/nav_rail.cpp
  src/ui/nav_rail.h
  src/ui/text_tone.cpp
  src/ui/update_banner.cpp
  src/ui/update_banner.h
  src/ui/text_tone.h
)
target_link_libraries(quicksilver_ui PUBLIC quicksilver_core Qt6::Widgets)

# Navigation rail icons (0.3.0): every PNG in resources/nav/ becomes
# ":/nav/<file>". Drop the files in and rebuild (CONFIGURE_DEPENDS re-globs);
# a missing icon is drawn as a monogram. See resources/nav/README.md.
file(GLOB QS_NAV_ICONS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/nav/*.png")
if(QS_NAV_ICONS)
  qt_add_resources(quicksilver_ui "nav_icons"
    PREFIX "/nav"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources/nav"
    FILES ${QS_NAV_ICONS})
endif()


# --- The app ---
qt_add_executable(Quicksilver WIN32
  src/main.cpp
  resources/resources.qrc
)
if(WIN32)
  # Exe icon for Explorer, the taskbar and Alt+Tab (regenerate with
  # resources/icons/make_icons.ps1). The window icon comes from the .qrc PNGs.
  target_sources(Quicksilver PRIVATE resources/quicksilver.rc)
endif()
target_link_libraries(Quicksilver PRIVATE quicksilver_ui)

# Copy the Qt runtime next to the exe after each build so it runs by double-click.
option(QS_DEPLOY_QT "Run windeployqt after building Quicksilver.exe" ON)
if(WIN32 AND QS_DEPLOY_QT)
  get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
  get_filename_component(QS_QT_BIN "${_qmake}" DIRECTORY)
  add_custom_command(TARGET Quicksilver POST_BUILD
    COMMAND "${QS_QT_BIN}/windeployqt.exe" --no-translations --no-compiler-runtime
            --no-system-d3d-compiler --no-opengl-sw --verbose 0 "$<TARGET_FILE:Quicksilver>"
    COMMENT "windeployqt Quicksilver.exe"
    VERBATIM)
endif()

# --- Tests (Qt Test, run with ctest) ---
enable_testing()
add_subdirectory(tests)
