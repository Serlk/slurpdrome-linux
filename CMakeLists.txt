cmake_minimum_required(VERSION 3.22)
project(Slurpdrome VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Quick QuickControls2 Network Sql DBus)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswresample libavfilter)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
qt_standard_project_setup(REQUIRES 6.8)

# Everything except the window: API client, library database, sync, audio engine, player.
add_library(slurp-core STATIC
    src/core/gid.h src/core/text.cpp src/core/text.h
    src/api/subsonic.cpp src/api/subsonic.h
    src/net/fetch.cpp src/net/fetch.h
    src/data/database.cpp src/data/database.h
    src/data/store.cpp src/data/store.h
    src/data/sources.cpp src/data/sources.h
    src/data/audiobooks.cpp src/data/audiobooks.h
    src/data/cue.cpp src/data/cue.h
    src/data/deduper.cpp src/data/deduper.h
    src/data/sync.cpp src/data/sync.h
    src/data/library.cpp src/data/library.h
    src/data/covers.cpp src/data/covers.h
    src/data/offline.cpp src/data/offline.h
    src/data/smart.cpp src/data/smart.h
    src/data/mixes.cpp src/data/mixes.h
    src/data/lyrics.cpp src/data/lyrics.h
    src/data/localscan.cpp src/data/localscan.h
    src/player/decoder.cpp src/player/decoder.h
    src/player/backend.h
    src/dlna/upnp.cpp src/dlna/upnp.h
    src/dlna/dlna.cpp src/dlna/dlna.h
    src/player/engine.cpp src/player/engine.h
    src/player/eq.cpp src/player/eq.h
    src/player/equalizer.cpp src/player/equalizer.h
    src/sys/inhibit.cpp src/sys/inhibit.h src/sys/device.cpp src/sys/device.h
    src/player/tempo.cpp src/player/tempo.h
    src/player/waveform.cpp src/player/waveform.h
    src/player/output.cpp src/player/output.h
    src/player/player.cpp src/player/player.h
    src/player/mpris.cpp src/player/mpris.h
    src/app.cpp src/app.h src/settings.h)
target_include_directories(slurp-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(slurp-core PUBLIC Qt6::Quick Qt6::Network Qt6::Sql Qt6::DBus PkgConfig::FFMPEG PkgConfig::PIPEWIRE)
target_compile_definitions(slurp-core PUBLIC SLURPDROME_VERSION="${PROJECT_VERSION}")
target_compile_options(slurp-core PRIVATE -Wall -Wextra)

qt_add_executable(slurpdrome src/main.cpp)
target_link_libraries(slurpdrome PRIVATE slurp-core Qt6::QuickControls2)
file(GLOB QML_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS qml/*.qml)
qt_add_resources(slurp-core assets PREFIX / FILES ${QML_FILES} qml/qmldir assets/slurpdrome.svg)

# Russian UI: needs Qt's lrelease (qt6-tools / qt6-qttools-dev); without it the app is English-only.
find_package(Qt6 QUIET COMPONENTS LinguistTools)
if(Qt6LinguistTools_FOUND)
    qt_add_lrelease(TS_FILES translations/slurpdrome_ru.ts translations/slurpdrome_en.ts QM_FILES_OUTPUT_VARIABLE QM_FILES)
    qt_add_resources(slurp-core translations PREFIX /i18n BASE ${CMAKE_CURRENT_BINARY_DIR} FILES ${QM_FILES})
else()
    message(STATUS "No Qt LinguistTools: building without translations")
endif()

install(TARGETS slurpdrome RUNTIME DESTINATION bin)
install(FILES assets/io.github.serlk.slurpdrome.desktop DESTINATION share/applications)
install(FILES assets/slurpdrome.svg DESTINATION share/icons/hicolor/scalable/apps RENAME io.github.serlk.slurpdrome.svg)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    foreach(t core sync engine live ui)
        qt_add_executable(${t}-tests tests/${t}_test.cpp)
        target_link_libraries(${t}-tests PRIVATE slurp-core Qt6::Test Qt6::QuickControls2)
        target_compile_definitions(${t}-tests PRIVATE FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests"
            SCREENS="${CMAKE_CURRENT_BINARY_DIR}/screens")
        add_test(NAME ${t} COMMAND ${t}-tests)
    endforeach()
    # offscreen: no window pops up, and the test runs on a machine without a display
    set_tests_properties(ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
    # talks to demo.navidrome.org; skips itself when the network is away
    set_tests_properties(live PROPERTIES LABELS live TIMEOUT 180)
endif()
