cmake_minimum_required(VERSION 3.22)
project(KegaRefusion VERSION 0.68.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Multimedia OpenGL OpenGLWidgets Network)
if(ANDROID)
    include(cmake/AndroidDependencies.cmake)
else()
    find_package(SDL2 2.0.14 REQUIRED CONFIG)
endif()
add_library(input_backend STATIC src/input/InputManager.h src/input/InputManager.cpp)
target_include_directories(input_backend PUBLIC src)
target_compile_definitions(input_backend PUBLIC SDL_MAIN_HANDLED)
target_link_libraries(input_backend PUBLIC Qt6::Core SDL2::SDL2 PRIVATE Qt6::Gui)
add_library(localization STATIC src/i18n/Localization.cpp src/i18n/Localization.h src/i18n/i18n.qrc)
target_include_directories(localization PUBLIC src)
target_link_libraries(localization PUBLIC Qt6::Core)
target_link_libraries(input_backend PUBLIC localization)
include(cmake/ArchiveDependencies.cmake)
include(cmake/AchievementsDependencies.cmake)
if(NOT ANDROID)
    include(cmake/NetplayDependencies.cmake)
endif()
include(cmake/Ggpo.cmake)
if(NOT ANDROID)
    include(cmake/VideoDependencies.cmake)
endif()
include(cmake/LuaDependencies.cmake)
add_library(rom_archive STATIC src/sc3000/Profile.cpp src/sc3000/Profile.h src/core/RomArchive.cpp src/core/RomArchive.h
    src/core/RomPatch.cpp src/core/RomPatch.h src/core/RomPatchSet.cpp src/core/RomPatchSet.h)
target_include_directories(rom_archive PUBLIC src)
target_link_libraries(rom_archive PUBLIC Qt6::Core localization PRIVATE kega_archive)
if(MSVC)
    target_compile_options(rom_archive PRIVATE /W4 /utf-8)
else()
    target_compile_options(rom_archive PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(ANDROID)
    add_library(kega_libco STATIC third_party/libco/aarch64.c)
else()
    add_library(kega_libco STATIC third_party/libco/amd64.c)
endif()
target_include_directories(kega_libco PUBLIC third_party/libco)
target_compile_definitions(kega_libco PRIVATE LIBCO_MP)
add_library(megald_media STATIC src/megald/media/media.c src/megald/media/media.h
    src/megald/media/qon.h src/megald/media/qoi2.h)
set_target_properties(megald_media PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(megald_media PUBLIC src)
add_library(core_host STATIC src/script/ScriptRuntime.cpp src/script/ScriptRuntime.h src/script/ScriptTypes.h
    src/script/ScriptStorage.cpp src/script/ScriptStorage.h
    src/script/ScriptTimeline.cpp src/script/ScriptTimeline.h
    src/core/DataFolders.cpp src/core/DataFolders.h
    src/core/LibretroHost.cpp src/core/LibretroHost.h src/core/LibretroHostLink.cpp src/core/LibretroHostApi.h
    src/core/DebugProject.cpp
    src/core/DebugProject.h
    src/core/DebugWatch.h
    src/core/DebugCoverage.cpp src/core/DebugCoverage.h src/core/DebugCoverageAbi.h
    src/core/DebugCoverageMap.cpp src/core/DebugCoverageMap.h
    src/core/DebugTrace.cpp src/core/DebugTrace.h src/core/DebugTraceAbi.h
    src/core/DebugTraceBuffer.cpp src/core/DebugTraceBuffer.h
    src/core/DebugExecution.cpp src/core/DebugExecution.h src/core/DebugExecutionAbi.h src/core/DebugAccess.h
    src/core/DebugInspection.cpp src/core/DebugInspection.h src/core/DebugInspectionAbi.h
    src/core/CartridgeProfile.h
    src/core/Cheats.cpp src/core/Cheats.h
    src/core/CheatImport.cpp src/core/CheatImport.h
    src/core/CheatSearch.cpp src/core/CheatSearch.h
    src/core/AchievementsClient.cpp src/core/AchievementsClient.h src/core/Achievements.h
    src/core/Mp3Stream.cpp src/core/Mp3Stream.h
    src/core/PapriumMusic.cpp src/core/PapriumMusic.h
    src/core/CoreFileSystem.cpp src/core/CoreFileSystem.h
    src/core/DiscMedia.cpp src/core/DiscMedia.h src/core/SegaCdBios.cpp src/core/SegaCdBios.h
    src/core/MegaDriveBios.cpp src/core/MegaDriveBios.h
    src/core/Sega32xBios.cpp src/core/Sega32xBios.h
    src/core/SegaLdBios.cpp src/core/SegaLdBios.h
    src/core/RewindBuffer.cpp src/core/RewindBuffer.h
    src/core/StatePatch.cpp src/core/StatePatch.h
    src/core/StateCompression.cpp src/core/StateCompression.h
    src/core/TasPlayback.cpp src/core/TasPlayback.h
    src/core/TasController.cpp src/core/TasController.h src/core/TasTypes.h
    src/core/MovieTape.cpp src/core/MovieTape.h
    src/core/TasInputEditor.cpp src/core/TasInputEditor.h
    src/core/MovieSession.cpp src/core/MovieSession.h
    src/core/VideoRecorder.cpp src/core/VideoRecorder.h
    src/core/FramePacer.cpp src/core/FramePacer.h
    src/core/BatterySave.cpp src/core/BatterySave.h
    src/net/NetplayTimeline.cpp src/net/NetplayTimeline.h
    src/net/NetRollbackSession.cpp src/net/NetRollbackSession.h)
target_include_directories(core_host PUBLIC src third_party/libretro PRIVATE third_party)
target_compile_definitions(core_host PRIVATE KEGA_VERSION="${PROJECT_VERSION}")
target_link_libraries(core_host PUBLIC Qt6::Core Qt6::Gui rom_archive localization rcheevos PRIVATE kega_lua megald_media kega_archive kega_ggpo kega_libco Qt6::Network kega_video_deps)
add_library(video_renderer STATIC
    src/ui/GamepadMenu.cpp src/ui/GamepadMenu.h src/ui/GamepadTextScroll.h
    src/ui/GamepadControls.cpp src/ui/GamepadControls.h
    src/ui/MenuControlsPage.cpp src/ui/MenuControlsPage.h
    src/ui/GamepadNetplay.cpp src/ui/GamepadNetplay.h
    src/ui/GamepadForm.cpp src/ui/GamepadForm.h
    src/ui/GamepadDialogs.cpp src/ui/GamepadDialogs.h
    src/ui/GameLibrary.cpp src/ui/GameLibrary.h
    src/ui/PacksSettingsPage.cpp src/ui/PacksSettingsPage.h src/ui/PackSettings.h
    src/ui/LibraryMediaCatalog.cpp src/ui/LibraryMediaCatalog.h src/ui/GamepadLibrary.cpp src/ui/GamepadLibrary.h
    src/ui/GamepadKeyboardLayouts.cpp src/ui/GamepadKeyboardLayouts.h
    src/ui/GameView.cpp src/ui/GameView.h src/ui/ShaderPreset.cpp src/ui/ShaderPipeline.cpp src/ui/ShaderPipeline.h
    src/ui/BlarggPass.cpp src/ui/BlarggKernel.cpp
    src/ui/WaylandMouseCapture.cpp src/ui/WaylandMouseCapture.h)
target_include_directories(video_renderer PUBLIC src)
target_link_libraries(video_renderer PUBLIC input_backend Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets localization rom_archive)
if(ANDROID)
    target_link_libraries(video_renderer PRIVATE EGL)
endif()
if(UNIX AND NOT APPLE AND NOT ANDROID)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
        pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
        find_program(WAYLAND_SCANNER wayland-scanner)
        set(WAYLAND_CAPTURE_XML_DIR "${WAYLAND_PROTOCOLS_DIR}/unstable")
        if(WAYLAND_CLIENT_FOUND AND WAYLAND_SCANNER AND
           EXISTS "${WAYLAND_CAPTURE_XML_DIR}/relative-pointer/relative-pointer-unstable-v1.xml" AND
           EXISTS "${WAYLAND_CAPTURE_XML_DIR}/pointer-constraints/pointer-constraints-unstable-v1.xml")
            set(WAYLAND_CAPTURE_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/wayland-capture")
            foreach(protocol IN ITEMS relative-pointer pointer-constraints)
                set(xml "${WAYLAND_CAPTURE_XML_DIR}/${protocol}/${protocol}-unstable-v1.xml")
                set(header "${WAYLAND_CAPTURE_GEN_DIR}/${protocol}-unstable-v1-client-protocol.h")
                set(code "${WAYLAND_CAPTURE_GEN_DIR}/${protocol}-unstable-v1-protocol.c")
                add_custom_command(OUTPUT "${header}" "${code}"
                    COMMAND ${CMAKE_COMMAND} -E make_directory "${WAYLAND_CAPTURE_GEN_DIR}"
                    COMMAND ${WAYLAND_SCANNER} client-header "${xml}" "${header}"
                    COMMAND ${WAYLAND_SCANNER} private-code "${xml}" "${code}"
                    DEPENDS "${xml}" VERBATIM)
                target_sources(video_renderer PRIVATE "${header}" "${code}")
            endforeach()
            target_include_directories(video_renderer PRIVATE "${WAYLAND_CAPTURE_GEN_DIR}")
            target_link_libraries(video_renderer PRIVATE PkgConfig::WAYLAND_CLIENT)
            target_compile_definitions(video_renderer PRIVATE KEGA_WAYLAND_CAPTURE=1)
            if(Qt6_VERSION VERSION_LESS 6.5)
                # Qt 6.4 predates QNativeInterface::QWaylandApplication. Its
                # Wayland handles are available through the older QPA interface.
                target_link_libraries(video_renderer PRIVATE Qt6::GuiPrivate)
            endif()
        endif()
    endif()
endif()
add_library(update_archive STATIC src/update/UpdateArchive.cpp)
target_include_directories(update_archive PUBLIC src)
target_link_libraries(update_archive PRIVATE kega_archive)
if(NOT ANDROID)
add_executable(KegaRefusionUpdater src/update/UpdateHelper.cpp)
target_link_libraries(KegaRefusionUpdater PRIVATE update_archive)
if(MINGW)
    target_link_options(KegaRefusionUpdater PRIVATE -static -municode)
    target_link_libraries(KegaRefusionUpdater PRIVATE user32 shell32)
endif()
endif()
set(KEGA_APP_SOURCES
    src/update/UpdateService.cpp src/update/UpdateService.h
    src/update/UpdateInstaller.cpp src/update/UpdateInstaller.h
    src/ui/UpdateDialog.cpp src/ui/UpdateDialog.h
    assets/app.qrc
    src/ui/ControlsPage.cpp src/ui/ControlsPage.h
    src/ui/CheatsDialog.cpp src/ui/CheatsDialog.h
    src/ui/CheatSearchDialog.cpp src/ui/CheatSearchDialog.h
    src/ui/AchievementsDialog.cpp src/ui/AchievementsDialog.h
    src/ui/AchievementPositionPicker.cpp src/ui/AchievementPositionPicker.h
    src/ui/AchievementNetwork.cpp src/ui/AchievementNetwork.h
    src/ui/ControllerDiagram.cpp src/ui/ControllerDiagram.h
    src/net/NetTransport.cpp src/net/NetTransport.h
    src/net/NetFileTransfer.cpp src/net/NetFileTransfer.h
    src/net/NetTransferWorker.cpp src/net/NetTransferWorker.h
    src/net/NetplayController.cpp src/net/NetplayController.h
    src/net/NetAddressDiscovery.cpp src/net/NetAddressDiscovery.h
    src/net/NetDatagramChannel.cpp src/net/NetDatagramChannel.h
    src/net/NetInterfaces.cpp src/net/NetInterfaces.h src/net/BoundHttpRequest.cpp src/net/BoundHttpRequest.h
    src/ui/NetplayLobby.cpp src/ui/NetplayLobby.h
    src/ui/NetplaySettingsPage.cpp src/ui/NetplaySettingsPage.h
    src/main.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h
    src/ui/MainWindow.cpp src/ui/MainWindow.h
    src/ui/ScKeyboardWidget.cpp src/ui/ScKeyboardWidget.h
    src/ui/PicoWindows.cpp src/ui/PicoWindows.h src/pico/Book.cpp src/pico/Book.h
    src/ui/LuaScriptsDialog.cpp src/ui/LuaScriptsDialog.h
    src/ui/GamepadScripts.cpp src/ui/GamepadScripts.h
    src/ui/ScriptPanelManager.cpp src/ui/ScriptPanelManager.h
    src/ui/DebugDialogs.cpp src/ui/DebugDialogs.h
    src/ui/CpuDebuggerDialog.cpp src/ui/CpuDebuggerDialog.h
    src/ui/TasEditorDialog.cpp src/ui/TasEditorDialog.h
    src/ui/MainWindowDebugProject.cpp
    src/ui/DebugWatchDialog.cpp
    src/ui/DebugWatchDialog.h
    src/ui/CoverageDialog.cpp src/ui/CoverageDialog.h
    src/ui/TraceDialog.cpp src/ui/TraceDialog.h
    src/ui/DebugInspectorWidgets.cpp src/ui/DebugInspectorWidgets.h
    src/ui/AudioOutput.cpp src/ui/AudioOutput.h src/ui/AudioOutputWorker.h)
if(ANDROID)
    qt_policy(SET QTP0002 NEW)
    find_package(Qt6 REQUIRED COMPONENTS CorePrivate)
    qt_add_executable(KegaRefusion ${KEGA_APP_SOURCES}
        src/android/AndroidStorage.cpp src/android/AndroidStorage.h
        src/android/AndroidPad.cpp src/android/AndroidPad.h)
    target_link_libraries(KegaRefusion PRIVATE Qt6::CorePrivate)
    target_link_options(KegaRefusion PRIVATE
        "-Wl,--exclude-libs,libavutil.a:libavcodec.a:libavformat.a:libcrypto.a:libSDL2.a"
        "-Wl,-z,max-page-size=16384")
    set(_package "${CMAKE_BINARY_DIR}/android-package")
    foreach(cue move confirm back)
        configure_file("assets/menu-sounds/${cue}.wav" "${_package}/res/raw/kega_${cue}.wav" COPYONLY)
    endforeach()
    foreach(lang en ru)
        configure_file("languages/${lang}.json" "${_package}/assets/languages/${lang}.json" COPYONLY)
    endforeach()
    configure_file("${Qt6_DIR}/../../../translations/qtbase_ru.qm" "${_package}/assets/languages/qtbase_ru.qm" COPYONLY)
    configure_file(android/AndroidManifest.xml "${_package}/AndroidManifest.xml" COPYONLY)
    configure_file(android/src/KegaActivity.java "${_package}/src/KegaActivity.java" COPYONLY)
    configure_file(android/res/mipmap-anydpi-v26/ic_launcher.xml "${_package}/res/mipmap-anydpi-v26/ic_launcher.xml" COPYONLY)
    configure_file(assets/app.png "${_package}/res/drawable-nodpi/kega.png" COPYONLY)
    # QLibrary opens independent cores in nativeLibraryDir. Let Android install
    # the libraries there instead of leaving them mapped inside the APK.
    file(READ "${Qt6_DIR}/../../../src/android/templates/build.gradle" _gradle)
    string(REPLACE "    sourceSets {" "    packagingOptions {\n        jniLibs { useLegacyPackaging = true }\n        resources.excludes += 'DebugProbesKt.bin'\n    }\n    sourceSets {" _gradle "${_gradle}")
    file(WRITE "${_package}/build.gradle" "${_gradle}")
    foreach(asset_dir pico-zones docs/signatures assets/scripts assets/shaders/examples)
        file(GLOB_RECURSE files CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/${asset_dir}"
             "${CMAKE_CURRENT_SOURCE_DIR}/${asset_dir}/*")
        string(REGEX REPLACE "^assets/" "" destination "${asset_dir}")
        foreach(item IN LISTS files)
            configure_file("${asset_dir}/${item}" "${_package}/assets/${destination}/${item}" COPYONLY)
        endforeach()
    endforeach()
    math(EXPR android_version_code
        "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
    set_target_properties(KegaRefusion PROPERTIES
        QT_ANDROID_EXTRA_LIBS "${CMAKE_SOURCE_DIR}/build/deps/android/prefix/lib/libcrypto_3.so;${CMAKE_SOURCE_DIR}/build/deps/android/prefix/lib/libssl_3.so"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${_package}"
        QT_ANDROID_PACKAGE_NAME io.github.citrongames.kegarefusion
        QT_ANDROID_APP_NAME "Kega Refusion"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 36
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_VERSION_CODE "${android_version_code}")
    foreach(core genesis_plus_gx_libretro genesis_plus_gx_libretro_linkpeer)
        set_property(TARGET KegaRefusion APPEND PROPERTY LINK_DEPENDS "${CMAKE_BINARY_DIR}/core/${core}.so")
        add_custom_command(TARGET KegaRefusion POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/android-build/libs/${ANDROID_ABI}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/core/${core}.so"
                "${CMAKE_BINARY_DIR}/android-build/libs/${ANDROID_ABI}/lib${core}.so")
    endforeach()
else()
    add_executable(KegaRefusion WIN32 ${KEGA_APP_SOURCES})
    add_dependencies(KegaRefusion KegaRefusionUpdater)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(KegaRefusion PRIVATE src/ui/LinuxDesktopEntry.cpp src/ui/LinuxDesktopEntry.h)
endif()
target_compile_definitions(KegaRefusion PRIVATE KEGA_VERSION="${PROJECT_VERSION}")
target_link_libraries(KegaRefusion PRIVATE update_archive core_host input_backend video_renderer localization Qt6::Widgets Qt6::Multimedia Qt6::Network OpenSSL::Crypto)
if(NOT ANDROID)
add_custom_command(TARGET KegaRefusion POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/languages" "$<TARGET_FILE_DIR:KegaRefusion>/languages"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/examples" "$<TARGET_FILE_DIR:KegaRefusion>/shaders")
endif()
if(MSVC)
    target_compile_options(core_host PRIVATE /W4 /utf-8)
    target_compile_options(video_renderer PRIVATE /W4 /utf-8)
    target_compile_options(KegaRefusion PRIVATE /W4 /utf-8)
else()
    target_compile_options(core_host PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(video_renderer PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(KegaRefusion PRIVATE -Wall -Wextra -Wpedantic)
endif()
include(CTest)
if(WIN32)
    target_link_libraries(KegaRefusion PRIVATE iphlpapi ws2_32)
endif()
if(BUILD_TESTING)
    add_executable(lua_window_tests tests/lua_window_tests.cpp src/ui/LuaScriptsDialog.cpp src/ui/LuaScriptsDialog.h)
    target_include_directories(lua_window_tests PRIVATE src)
    target_link_libraries(lua_window_tests PRIVATE localization Qt6::Widgets)
    add_test(NAME lua_window_tests COMMAND lua_window_tests "${CMAKE_SOURCE_DIR}")
    set_tests_properties(lua_window_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(lua_panel_view_tests tests/lua_panel_view_tests.cpp
        src/ui/ScriptPanelManager.cpp src/ui/ScriptPanelManager.h)
    target_include_directories(lua_panel_view_tests PRIVATE src)
    target_link_libraries(lua_panel_view_tests PRIVATE Qt6::Widgets)
    add_test(NAME lua_panel_view_tests COMMAND lua_panel_view_tests)
    set_tests_properties(lua_panel_view_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(lua_runtime_tests tests/lua_runtime_tests.cpp)
    target_link_libraries(lua_runtime_tests PRIVATE core_host)
    add_executable(lua_timeline_tests tests/lua_timeline_tests.cpp)
    target_link_libraries(lua_timeline_tests PRIVATE core_host)
    add_executable(lua_showcase_tests EXCLUDE_FROM_ALL tests/lua_showcase_tests.cpp assets/app.qrc)
    target_link_libraries(lua_showcase_tests PRIVATE core_host video_renderer)
    add_executable(lua_benchmark EXCLUDE_FROM_ALL tests/lua_benchmark.cpp)
    target_link_libraries(lua_benchmark PRIVATE core_host)
    add_executable(lua_timeline_benchmark EXCLUDE_FROM_ALL tests/lua_timeline_benchmark.cpp)
    target_link_libraries(lua_timeline_benchmark PRIVATE core_host)
    add_executable(lua_automation_tests tests/lua_automation_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(lua_automation_tests PRIVATE core_host)
    add_executable(lua_session_tests tests/lua_session_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(lua_session_tests PRIVATE core_host)
    target_compile_definitions(lua_session_tests PRIVATE KEGA_LUA_MOVIE_TESTS KEGA_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
    add_executable(update_installer_tests tests/update_installer_tests.cpp)
    target_link_libraries(update_installer_tests PRIVATE update_archive kega_archive)
    if(MSVC)
        target_compile_options(update_installer_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(update_installer_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME update_installer_tests COMMAND update_installer_tests)
    add_executable(audio_backend_probe tests/audio_backend_probe.cpp)
    target_link_libraries(audio_backend_probe PRIVATE Qt6::Core Qt6::Multimedia)
    add_executable(video_recording_tests tests/video_recording_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(video_recording_tests PRIVATE core_host)
    foreach(bios_test IN ITEMS bios_resolution_tests bios_host_tests megald_bios_tests megald_host_tests)
        add_executable(${bios_test} tests/${bios_test}.cpp)
        target_link_libraries(${bios_test} PRIVATE core_host)
    endforeach()
    foreach(cheat_test IN ITEMS cheat_search_tests cheat_import_tests cheat_integration_tests)
        add_executable(${cheat_test} tests/${cheat_test}.cpp)
        target_link_libraries(${cheat_test} PRIVATE core_host)
    endforeach()
    add_test(NAME cheat_search_tests COMMAND cheat_search_tests)
    add_test(NAME cheat_import_tests COMMAND cheat_import_tests)
    add_executable(cheat_ui_tests tests/cheat_ui_tests.cpp src/ui/CheatsDialog.cpp src/ui/CheatsDialog.h
        src/ui/CheatSearchDialog.cpp src/ui/CheatSearchDialog.h)
    target_link_libraries(cheat_ui_tests PRIVATE core_host Qt6::Widgets)

    add_executable(rom_patch_tests tests/rom_patch_tests.cpp)
    target_link_libraries(rom_patch_tests PRIVATE rom_archive kega_z)
    add_test(NAME rom_patch_tests COMMAND rom_patch_tests)
    add_executable(mini2_tests tests/mini2_tests.c)
    set_target_properties(mini2_tests PROPERTIES AUTOMOC OFF)
    target_link_libraries(mini2_tests PRIVATE kega_z)
    add_test(NAME mini2_tests COMMAND mini2_tests)
    add_executable(cheat_session_tests tests/cheat_session_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(cheat_session_tests PRIVATE core_host input_backend Qt6::Core Qt6::Gui)

    get_target_property(KEGA_DEBUG_UI_SOURCES KegaRefusion SOURCES)
    list(FILTER KEGA_DEBUG_UI_SOURCES EXCLUDE REGEX "src/main\\.cpp$")
    add_executable(video_ui_tests tests/video_ui_tests.cpp ${KEGA_DEBUG_UI_SOURCES})
    target_link_libraries(video_ui_tests PRIVATE update_archive core_host input_backend video_renderer localization Qt6::Widgets Qt6::Multimedia Qt6::Network OpenSSL::Crypto)
    if(WIN32)
        target_link_libraries(video_ui_tests PRIVATE iphlpapi ws2_32)
    endif()
    add_executable(menu_controls_tests tests/menu_controls_tests.cpp src/ui/ControlsPage.cpp src/ui/ControlsPage.h src/ui/ControllerDiagram.cpp src/ui/ControllerDiagram.h assets/app.qrc)
    target_link_libraries(menu_controls_tests PRIVATE video_renderer)
    add_test(NAME menu_controls_tests COMMAND menu_controls_tests)
    set_tests_properties(menu_controls_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(library_media_tests tests/library_media_tests.cpp)
    target_link_libraries(library_media_tests PRIVATE video_renderer)
    add_test(NAME library_media_tests COMMAND library_media_tests)
    add_test(NAME bundled_dat_tests COMMAND ${CMAKE_COMMAND}
        "-DTEST_PROGRAM=$<TARGET_FILE:library_media_tests>"
        "-DDATABASES=${CMAKE_CURRENT_SOURCE_DIR}/docs/signatures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/bundled_dat_tests.cmake")
    set_tests_properties(library_media_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(gamepad_workflows_tests tests/gamepad_workflows_tests.cpp src/ui/AchievementsDialog.cpp src/ui/AchievementsDialog.h)
    target_link_libraries(gamepad_workflows_tests PRIVATE video_renderer)
    add_test(NAME gamepad_workflows_tests COMMAND gamepad_workflows_tests)
    set_tests_properties(gamepad_workflows_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(game_library_tests tests/game_library_tests.cpp)
    target_link_libraries(game_library_tests PRIVATE video_renderer)
    add_test(NAME game_library_tests COMMAND game_library_tests "${CMAKE_SOURCE_DIR}")
    set_tests_properties(game_library_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(debug_menu_tests tests/debug_menu_tests.cpp
        tests/UiPresentationTrace.cpp tests/UiPresentationTrace.h ${KEGA_DEBUG_UI_SOURCES})
    target_link_libraries(debug_menu_tests PRIVATE update_archive core_host input_backend video_renderer localization Qt6::Widgets Qt6::Multimedia Qt6::Network OpenSSL::Crypto)
    if(WIN32)
        target_link_libraries(debug_menu_tests PRIVATE iphlpapi ws2_32 psapi)
    endif()
    add_test(NAME debug_menu_tests COMMAND debug_menu_tests "${CMAKE_SOURCE_DIR}")
    add_test(NAME couch_lua COMMAND debug_menu_tests "${CMAKE_SOURCE_DIR}" --couch-lua)
    set_tests_properties(couch_lua PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    set_tests_properties(debug_menu_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME fullscreen_persistence COMMAND debug_menu_tests "${CMAKE_SOURCE_DIR}" --fullscreen-persistence)
    set_tests_properties(fullscreen_persistence PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(EXISTS "${CMAKE_BINARY_DIR}/core/genesis_plus_gx_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}")
        add_test(NAME gamepad_ui_tests COMMAND debug_menu_tests "${CMAKE_SOURCE_DIR}"
            "${CMAKE_BINARY_DIR}/core/genesis_plus_gx_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}" --gamepad-ui)
        set_tests_properties(gamepad_ui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME pico_workspace COMMAND debug_menu_tests "${CMAKE_SOURCE_DIR}"
            "${CMAKE_BINARY_DIR}/core/genesis_plus_gx_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}" --pico-workspace)
        set_tests_properties(pico_workspace PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME couch_pad_routing COMMAND debug_menu_tests "${CMAKE_SOURCE_DIR}"
            "${CMAKE_BINARY_DIR}/core/genesis_plus_gx_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}" --couch-pad-routing)
        add_test(NAME couch_lua_session COMMAND debug_menu_tests "${CMAKE_SOURCE_DIR}"
            "${CMAKE_BINARY_DIR}/core/genesis_plus_gx_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}" --couch-lua-session)
        set_tests_properties(couch_lua_session PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME couch_acceptance COMMAND debug_menu_tests "${CMAKE_SOURCE_DIR}"
            "${CMAKE_BINARY_DIR}/core/genesis_plus_gx_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}" --couch-acceptance)
        set_tests_properties(couch_pad_routing couch_acceptance PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    add_executable(netplay_quality_ui_tests tests/netplay_quality_ui_tests.cpp
        src/ui/NetplayLobby.cpp src/ui/NetplayLobby.h)
    target_include_directories(netplay_quality_ui_tests PRIVATE src)
    target_link_libraries(netplay_quality_ui_tests PRIVATE video_renderer localization Qt6::Widgets Qt6::Network)
    add_test(NAME netplay_quality_ui_tests COMMAND netplay_quality_ui_tests "${CMAKE_SOURCE_DIR}")
    set_tests_properties(netplay_quality_ui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(netplay_quality_tests tests/netplay_quality_tests.cpp)
    target_include_directories(netplay_quality_tests PRIVATE src)
    add_test(NAME netplay_quality_tests COMMAND netplay_quality_tests)
    add_executable(net_datagram_channel_tests tests/net_datagram_channel_tests.cpp src/net/NetDatagramChannel.cpp src/net/NetDatagramChannel.h)
    target_include_directories(net_datagram_channel_tests PRIVATE src)
    target_link_libraries(net_datagram_channel_tests PRIVATE Qt6::Core Qt6::Network OpenSSL::Crypto)
    add_test(NAME net_datagram_channel_tests COMMAND net_datagram_channel_tests)
    add_executable(net_interfaces_tests tests/net_interfaces_tests.cpp src/net/NetInterfaces.cpp)
    target_include_directories(net_interfaces_tests PRIVATE src)
    target_link_libraries(net_interfaces_tests PRIVATE Qt6::Core Qt6::Network)
    if(WIN32)
        target_link_libraries(net_interfaces_tests PRIVATE iphlpapi ws2_32)
    endif()
    add_test(NAME net_interfaces_tests COMMAND net_interfaces_tests)
    add_executable(net_address_tests tests/net_address_tests.cpp src/net/NetAddressDiscovery.cpp src/net/NetAddressDiscovery.h
    src/net/NetInterfaces.cpp src/net/NetInterfaces.h src/net/BoundHttpRequest.cpp src/net/BoundHttpRequest.h)
    target_include_directories(net_address_tests PRIVATE src)
    target_link_libraries(net_address_tests PRIVATE Qt6::Core Qt6::Network)
    if(WIN32)
        target_link_libraries(net_address_tests PRIVATE iphlpapi ws2_32)
    endif()
    add_test(NAME net_address_tests COMMAND net_address_tests)
    add_executable(netplay_session_tests tests/netplay_session_tests.cpp
        src/core/EmulationSession.cpp src/core/EmulationSession.h
        src/net/NetplayController.cpp src/net/NetplayController.h
    src/net/NetAddressDiscovery.cpp src/net/NetAddressDiscovery.h
    src/net/NetDatagramChannel.cpp src/net/NetDatagramChannel.h
    src/net/NetInterfaces.cpp src/net/NetInterfaces.h src/net/BoundHttpRequest.cpp src/net/BoundHttpRequest.h
        src/net/NetTransport.cpp src/net/NetTransport.h
        src/net/NetFileTransfer.cpp src/net/NetFileTransfer.h
        src/net/NetTransferWorker.cpp src/net/NetTransferWorker.h
        src/ui/NetplayLobby.cpp src/ui/NetplayLobby.h)
    # Explicit local-ROM integration probe; not registered with CTest.
    get_target_property(GG_MATCH_SESSION_SOURCES netplay_session_tests SOURCES)
    list(REMOVE_ITEM GG_MATCH_SESSION_SOURCES tests/netplay_session_tests.cpp)
    add_executable(pico_netplay_tests tests/pico_netplay_tests.cpp ${GG_MATCH_SESSION_SOURCES})
    target_compile_definitions(pico_netplay_tests PRIVATE KEGA_NETPLAY_TEST_INPUTS)
    target_link_libraries(pico_netplay_tests PRIVATE video_renderer core_host Qt6::Widgets Qt6::Network OpenSSL::Crypto)
    if(WIN32)
        target_link_libraries(pico_netplay_tests PRIVATE iphlpapi ws2_32)
    endif()
    add_executable(gg_link_match_probe EXCLUDE_FROM_ALL tests/gg_link_match_probe.cpp ${GG_MATCH_SESSION_SOURCES})
    target_compile_definitions(gg_link_match_probe PRIVATE KEGA_NETPLAY_TEST_INPUTS)
    target_link_libraries(gg_link_match_probe PRIVATE video_renderer core_host Qt6::Widgets Qt6::Network OpenSSL::Crypto)
    if(WIN32)
        target_link_libraries(gg_link_match_probe PRIVATE iphlpapi ws2_32)
    endif()
    target_compile_definitions(netplay_session_tests PRIVATE KEGA_NETPLAY_TEST_INPUTS)
    target_link_libraries(netplay_session_tests PRIVATE video_renderer core_host Qt6::Widgets Qt6::Network OpenSSL::Crypto)
    if(WIN32)
        target_link_libraries(netplay_session_tests PRIVATE iphlpapi ws2_32)
    endif()
    add_executable(ggpo_packet_tests tests/ggpo_packet_tests.cpp)
    target_include_directories(ggpo_packet_tests PRIVATE "${CMAKE_SOURCE_DIR}/build/deps/ggpo-src/lib/ggpo")
    target_link_libraries(ggpo_packet_tests PRIVATE kega_ggpo)
    if(MSVC)
        target_compile_options(ggpo_packet_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(ggpo_packet_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ggpo_packet_tests COMMAND ggpo_packet_tests)
    add_executable(net_file_tests tests/net_file_tests.cpp src/net/NetFileTransfer.cpp
        src/net/NetTransferWorker.cpp src/net/NetTransferWorker.h)
    target_link_libraries(net_file_tests PRIVATE core_host Qt6::Core localization)
    add_test(NAME net_file_tests COMMAND net_file_tests)
    add_executable(localization_tests tests/localization_tests.cpp)
    target_link_libraries(localization_tests PRIVATE localization Qt6::Core)
    add_test(NAME localization_tests COMMAND localization_tests "${CMAKE_SOURCE_DIR}")
    add_executable(expansion_metrics_tests tests/expansion_metrics_tests.cpp)
    target_link_libraries(expansion_metrics_tests PRIVATE core_host)
    add_executable(core32x_game_probe tools/core32x-game-probe.cpp)
    target_link_libraries(core32x_game_probe PRIVATE core_host)
    # Explicit opt-in execution: requires user-provided 32X BIOS, never bundled.
    add_executable(core32x_video_integration_tests tests/core32x_video_integration_tests.cpp)
    target_link_libraries(core32x_video_integration_tests PRIVATE core_host)
    add_executable(cd_benchmark tools/cd-benchmark.cpp)
    target_link_libraries(cd_benchmark PRIVATE core_host)
    if(WIN32)
        target_link_libraries(cd_benchmark PRIVATE psapi)
    endif()
    add_executable(mp3_tests tests/mp3_tests.cpp)
    target_link_libraries(mp3_tests PRIVATE core_host)
    add_executable(cd_tests tests/cd_tests.cpp)
    target_link_libraries(cd_tests PRIVATE core_host)
    add_executable(firecore_profile_tests tests/firecore_profile_tests.cpp)
    target_include_directories(firecore_profile_tests PRIVATE src)
    target_link_libraries(firecore_profile_tests PRIVATE Qt6::Core)
    add_test(NAME firecore_profile COMMAND firecore_profile_tests)
    add_executable(pico_ui_tests tests/pico_ui_tests.cpp assets/app.qrc src/ui/ControllerDiagram.cpp src/ui/PicoWindows.cpp src/core/EmulationSession.cpp src/pico/Book.cpp)
    target_link_libraries(pico_ui_tests PRIVATE core_host input_backend Qt6::Widgets Qt6::Network)
    add_executable(pico_audio_switch_tests tests/pico_audio_switch_tests.cpp)
    target_link_libraries(pico_audio_switch_tests PRIVATE core_host)
    add_executable(copera_chip_tests tests/copera_chip_tests.c src/pico/copera/vendor/ymz263b.c)
    target_include_directories(copera_chip_tests PRIVATE src)
    add_test(NAME copera_chips COMMAND copera_chip_tests)
    add_executable(copera_host_tests tests/copera_host_tests.cpp)
    target_link_libraries(copera_host_tests PRIVATE core_host)
    add_executable(sc3000_tests tests/sc3000_tests.cpp src/ui/ScKeyboardWidget.cpp)
    target_link_libraries(sc3000_tests PRIVATE core_host Qt6::Widgets)
    add_executable(pico_host_tests tests/pico_host_tests.cpp)
    target_link_libraries(pico_host_tests PRIVATE core_host)
    add_executable(firecore_host_tests tests/firecore_host_tests.cpp)
    target_link_libraries(firecore_host_tests PRIVATE core_host kega_archive)
    add_executable(firecore_bank_tests tests/firecore_bank_tests.cpp)
    target_link_libraries(firecore_bank_tests PRIVATE core_host)
    add_executable(archive_tests tests/archive_tests.cpp)
    target_link_libraries(archive_tests PRIVATE rom_archive kega_archive)
    add_test(NAME archive_tests COMMAND archive_tests)
    add_executable(achievements_client_tests tests/achievements_client_tests.cpp)
    target_link_libraries(achievements_client_tests PRIVATE core_host)
    add_test(NAME achievements_client_tests COMMAND achievements_client_tests)
    add_executable(rcheevos_failure_tests tests/rcheevos_failure_tests.c)
    target_link_libraries(rcheevos_failure_tests PRIVATE rcheevos)
    target_compile_definitions(rcheevos_failure_tests PRIVATE RC_DISABLE_LUA RC_CLIENT_SUPPORTS_HASH)
    add_test(NAME rcheevos_failure_tests COMMAND rcheevos_failure_tests)
    add_executable(libco_context_tests tests/libco_context_tests.cpp)
    target_link_libraries(libco_context_tests PRIVATE kega_libco)
    add_test(NAME libco_context_tests COMMAND libco_context_tests)
    add_executable(link_cable_probe tests/link_cable_probe.cpp)
    target_link_libraries(link_cable_probe PRIVATE core_host)
    add_executable(movie_integration_tests tests/movie_integration_tests.cpp)
    target_link_libraries(movie_integration_tests PRIVATE core_host)
    add_executable(netplay_achievement_tests tests/netplay_achievement_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(netplay_achievement_tests PRIVATE core_host Qt6::Core Qt6::Gui)
    add_executable(netplay_rewind_tests tests/netplay_rewind_tests.cpp)
    target_link_libraries(netplay_rewind_tests PRIVATE core_host Qt6::Core Qt6::Gui)
    add_executable(netplay_achievement_rollback_tests tests/netplay_achievement_rollback_tests.cpp)
    target_link_libraries(netplay_achievement_rollback_tests PRIVATE core_host Qt6::Core Qt6::Gui)
    add_executable(achievements_host_tests tests/achievements_host_tests.cpp)
    target_link_libraries(achievements_host_tests PRIVATE core_host)
    add_executable(movie_tape_tests tests/movie_tape_tests.cpp)
    target_link_libraries(movie_tape_tests PRIVATE core_host)
    add_test(NAME movie_tape_tests COMMAND movie_tape_tests)
    add_executable(tas_seek_probe tools/tas-seek-probe.cpp)
    target_link_libraries(tas_seek_probe PRIVATE core_host)
    add_executable(reset_replay_probe tools/reset-replay-probe.cpp)
    target_link_libraries(reset_replay_probe PRIVATE core_host)
    add_executable(tas_session_tests tests/tas_session_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(tas_session_tests PRIVATE core_host)
    add_executable(tas_ui_tests tests/tas_ui_tests.cpp src/ui/TasEditorDialog.cpp src/ui/TasEditorDialog.h assets/app.qrc)
    target_link_libraries(tas_ui_tests PRIVATE core_host Qt6::Widgets)
    add_test(NAME tas_ui_tests COMMAND tas_ui_tests)
    if(UNIX AND NOT APPLE AND NOT ANDROID)
        set_tests_properties(tas_ui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    add_executable(tas_input_tests tests/tas_input_tests.cpp)
    target_link_libraries(tas_input_tests PRIVATE core_host)
    add_test(NAME tas_input_tests COMMAND tas_input_tests)
    add_executable(input_tests tests/input_tests.cpp)
    target_link_libraries(input_tests PRIVATE input_backend Qt6::Gui)
    add_test(NAME input_tests COMMAND input_tests)
    add_executable(osd_tests tests/osd_tests.cpp assets/app.qrc)
    target_include_directories(osd_tests PRIVATE src)
    target_link_libraries(osd_tests PRIVATE video_renderer)
    if(MSVC)
        target_compile_options(osd_tests PRIVATE /W4 /utf-8)
    endif()
    add_test(NAME osd_tests COMMAND osd_tests)
    if(UNIX AND NOT APPLE AND NOT ANDROID)
        set_tests_properties(osd_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    add_executable(android_touch_tests tests/android_touch_tests.cpp)
    target_include_directories(android_touch_tests PRIVATE src)
    target_link_libraries(android_touch_tests PRIVATE Qt6::Core)
    add_test(NAME android_touch_tests COMMAND android_touch_tests)
    add_executable(shader_tests tests/shader_tests.cpp assets/app.qrc)
    target_link_libraries(shader_tests PRIVATE video_renderer)
    add_executable(mmpx_tests tests/mmpx_tests.cpp assets/app.qrc)
    target_link_libraries(mmpx_tests PRIVATE video_renderer core_host)
    option(KEGA_TEST_OPENGL "Register native GPU shader tests (requires a working display/OpenGL)" OFF)
    if(KEGA_TEST_OPENGL)
        add_test(NAME shader_gpu_tests COMMAND shader_tests)
        add_test(NAME mmpx_gpu_tests COMMAND mmpx_tests)
    endif()
    add_test(NAME shader_preset_tests COMMAND shader_tests --parser-only)
    if(UNIX AND NOT APPLE AND NOT ANDROID)
        set_tests_properties(shader_preset_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    add_executable(audio_queue_tests tests/audio_queue_tests.cpp)
    target_include_directories(audio_queue_tests PRIVATE src)
    target_link_libraries(audio_queue_tests PRIVATE Qt6::Core)
    add_test(NAME audio_queue_tests COMMAND audio_queue_tests)
    add_executable(audio_output_tests tests/audio_output_tests.cpp src/ui/AudioOutput.cpp src/ui/AudioOutput.h src/ui/AudioOutputWorker.h)
    target_include_directories(audio_output_tests PRIVATE src)
    target_compile_definitions(audio_output_tests PRIVATE KEGA_AUDIO_DIAGNOSTICS)
    target_link_libraries(audio_output_tests PRIVATE Qt6::Core Qt6::Multimedia localization)
    add_test(NAME audio_output_tests COMMAND audio_output_tests)
    # Explicit real-ROM/device diagnostic, never run automatically by CTest.
    add_executable(audio_load_probe EXCLUDE_FROM_ALL tests/audio_load_probe.cpp
        src/core/EmulationSession.cpp src/core/EmulationSession.h
        src/ui/AudioOutput.cpp src/ui/AudioOutput.h src/ui/AudioOutputWorker.h)
    target_compile_definitions(audio_load_probe PRIVATE KEGA_AUDIO_DIAGNOSTICS)
    target_link_libraries(audio_load_probe PRIVATE core_host Qt6::Multimedia)

    add_executable(battery_tests tests/battery_tests.cpp)
    target_link_libraries(battery_tests PRIVATE core_host)
    add_test(NAME battery_policy_tests COMMAND battery_tests)
    add_executable(rewind_audio_tests tests/rewind_audio_tests.cpp)
    target_link_libraries(rewind_audio_tests PRIVATE core_host)
    add_test(NAME rewind_audio_pcm COMMAND rewind_audio_tests)
    add_executable(rewind_tests tests/rewind_tests.cpp)
    target_link_libraries(rewind_tests PRIVATE core_host)
    add_test(NAME rewind_tests COMMAND rewind_tests)
    add_executable(pacing_tests tests/pacing_tests.cpp src/core/FramePacer.cpp)
    target_include_directories(pacing_tests PRIVATE src)
    target_link_libraries(pacing_tests PRIVATE Qt6::Core)
    add_test(NAME pacing_tests COMMAND pacing_tests)
    add_executable(speed_benchmark tools/speed-benchmark.cpp)
    target_link_libraries(speed_benchmark PRIVATE core_host)
    add_executable(rewind_benchmark tools/rewind-benchmark.cpp)
    target_link_libraries(rewind_benchmark PRIVATE core_host)
    add_executable(coverage_view_tests tests/coverage_view_tests.cpp src/ui/CoverageDialog.cpp src/ui/CoverageDialog.h)
    target_include_directories(coverage_view_tests PRIVATE src)
    target_link_libraries(coverage_view_tests PRIVATE Qt6::Widgets localization)
    add_test(NAME coverage_view_tests COMMAND coverage_view_tests)
    set_tests_properties(coverage_view_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(trace_view_tests tests/trace_view_tests.cpp src/ui/TraceDialog.cpp src/ui/TraceDialog.h)
    target_include_directories(trace_view_tests PRIVATE src)
    target_link_libraries(trace_view_tests PRIVATE Qt6::Widgets localization)
    add_test(NAME trace_view_tests COMMAND trace_view_tests)
    set_tests_properties(trace_view_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(inspection_view_tests tests/inspection_view_tests.cpp
        src/ui/DebugInspectorWidgets.cpp src/ui/DebugInspectorWidgets.h
        src/ui/DebugDialogs.cpp src/ui/DebugDialogs.h)
    target_include_directories(inspection_view_tests PRIVATE src)
    target_link_libraries(inspection_view_tests PRIVATE Qt6::Widgets localization)
    add_test(NAME inspection_view_tests COMMAND inspection_view_tests)
    set_tests_properties(inspection_view_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(cpu_debugger_view_tests tests/cpu_debugger_view_tests.cpp
        src/ui/CpuDebuggerDialog.cpp src/ui/CpuDebuggerDialog.h)
    target_include_directories(cpu_debugger_view_tests PRIVATE src)
    target_link_libraries(cpu_debugger_view_tests PRIVATE Qt6::Widgets localization)
    add_test(NAME cpu_debugger_view_tests COMMAND cpu_debugger_view_tests)
    set_tests_properties(cpu_debugger_view_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(debug_execution_session_tests tests/debug_execution_session_tests.cpp
        src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(debug_execution_session_tests PRIVATE core_host)
    add_executable(sh2_debug_decoder_tests tests/sh2_debug_decoder_tests.c src/coredebug/sh2_disasm.c)
    target_include_directories(sh2_debug_decoder_tests PRIVATE src src/core)
    target_compile_options(sh2_debug_decoder_tests PRIVATE -UNDEBUG)
    add_test(NAME sh2_debug_decoder COMMAND sh2_debug_decoder_tests)
    add_executable(debug_expansion_tests tests/debug_expansion_tests.cpp
        src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(debug_expansion_tests PRIVATE core_host)
    add_executable(debug_trace_native_tests tests/debug_trace_native_tests.cpp)
    target_include_directories(debug_trace_native_tests PRIVATE src third_party/libretro)
    target_link_libraries(debug_trace_native_tests PRIVATE Qt6::Core)
    add_executable(debug_coverage_native_tests tests/debug_coverage_native_tests.cpp)
    target_include_directories(debug_coverage_native_tests PRIVATE src third_party/libretro)
    target_link_libraries(debug_coverage_native_tests PRIVATE Qt6::Core)
    add_executable(debug_coverage_host_tests tests/debug_coverage_host_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(debug_coverage_host_tests PRIVATE core_host)
    add_executable(debug_project_host_tests tests/debug_project_host_tests.cpp)
    target_link_libraries(debug_project_host_tests PRIVATE core_host)
    add_executable(debug_project_tests tests/debug_project_tests.cpp)
    target_link_libraries(debug_project_tests PRIVATE core_host)
    add_test(NAME debug_project COMMAND debug_project_tests)
    add_executable(debug_watch_view_tests tests/debug_watch_view_tests.cpp src/ui/DebugWatchDialog.cpp src/ui/DebugWatchDialog.h)
    target_include_directories(debug_watch_view_tests PRIVATE src)
    target_link_libraries(debug_watch_view_tests PRIVATE Qt6::Widgets localization)
    add_test(NAME debug_watch_view COMMAND debug_watch_view_tests)
    set_tests_properties(debug_watch_view PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(debug_coverage_map_tests tests/debug_coverage_map_tests.cpp)
    target_link_libraries(debug_coverage_map_tests PRIVATE core_host)
    add_test(NAME debug_coverage_map COMMAND debug_coverage_map_tests)
    add_executable(debug_exception_tests tests/debug_exception_tests.cpp
        src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(debug_exception_tests PRIVATE core_host)
    add_executable(debug_trace_host_tests tests/debug_trace_host_tests.cpp)
    target_link_libraries(debug_trace_host_tests PRIVATE core_host)
    add_executable(debug_trace_buffer_tests tests/debug_trace_buffer_tests.cpp)
    target_link_libraries(debug_trace_buffer_tests PRIVATE core_host)
    add_test(NAME debug_trace_buffer COMMAND debug_trace_buffer_tests)
    add_executable(debug_execution_tests tests/debug_execution_tests.cpp)
    target_link_libraries(debug_execution_tests PRIVATE core_host)
    add_executable(inspection_core_tests tests/inspection_core_tests.cpp)
    target_link_libraries(inspection_core_tests PRIVATE core_host)
    add_executable(inspection_session_tests tests/inspection_session_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(inspection_session_tests PRIVATE core_host)
    add_executable(debug_fm_tests tests/debug_fm_tests.cpp)
    target_link_libraries(debug_fm_tests PRIVATE core_host)
    add_executable(debug_controls_tests tests/debug_controls_tests.cpp)
    target_link_libraries(debug_controls_tests PRIVATE core_host)
    add_executable(multitap_tests tests/multitap_tests.cpp)
    target_link_libraries(multitap_tests PRIVATE core_host)
    add_executable(sms_rewind_tests tests/sms_rewind_tests.cpp)
    target_link_libraries(sms_rewind_tests PRIVATE core_host)
    add_executable(controller_devices_tests tests/controller_devices_tests.cpp)
    target_link_libraries(controller_devices_tests PRIVATE core_host)
    add_executable(core_integration_tests tests/core_integration_tests.cpp)
    target_link_libraries(core_integration_tests PRIVATE core_host kega_archive)
    add_executable(session_tests tests/session_tests.cpp src/core/EmulationSession.cpp src/core/EmulationSession.h)
    target_link_libraries(session_tests PRIVATE core_host Qt6::Core)
    set(KEGA_TEST_CORE "" CACHE FILEPATH "Genesis Plus GX libretro binary for integration tests")
    if(KEGA_TEST_CORE)
        add_test(NAME gamepad_netplay_session COMMAND netplay_session_tests "${KEGA_TEST_CORE}" --gamepad)
        add_test(NAME gamepad_netplay_link COMMAND netplay_session_tests "${KEGA_TEST_CORE}" --gamepad --link)
        add_test(NAME gamepad_netplay_moderation COMMAND netplay_session_tests "${KEGA_TEST_CORE}" --gamepad --moderation)
        add_test(NAME sms_team_netplay COMMAND netplay_session_tests "${KEGA_TEST_CORE}" --sms-team)
        set_tests_properties(gamepad_netplay_session gamepad_netplay_link gamepad_netplay_moderation sms_team_netplay
            PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 65)
        add_test(NAME debug_exceptions COMMAND debug_exception_tests "${KEGA_TEST_CORE}")
        add_test(NAME debug_execution COMMAND debug_execution_tests "${KEGA_TEST_CORE}")
        add_test(NAME debug_expansion COMMAND debug_expansion_tests "${KEGA_TEST_CORE}")
        add_test(NAME debug_execution_session COMMAND debug_execution_session_tests "${KEGA_TEST_CORE}")
        add_test(NAME inspection_core COMMAND inspection_core_tests "${KEGA_TEST_CORE}")
        add_test(NAME inspection_session COMMAND inspection_session_tests "${KEGA_TEST_CORE}")
        add_test(NAME video_ui COMMAND video_ui_tests "${CMAKE_SOURCE_DIR}" "${KEGA_TEST_CORE}")
        set_tests_properties(video_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        find_program(KEGA_FFMPEG_EXECUTABLE ffmpeg)
        find_program(KEGA_FFPROBE_EXECUTABLE ffprobe)
        if(KEGA_FFMPEG_EXECUTABLE AND KEGA_FFPROBE_EXECUTABLE)
            add_test(NAME video_recording COMMAND video_recording_tests "${KEGA_TEST_CORE}")
        endif()
        add_test(NAME tas_session COMMAND tas_session_tests "${KEGA_TEST_CORE}")
        add_test(NAME movie_integration COMMAND movie_integration_tests "${KEGA_TEST_CORE}")
        add_test(NAME netplay_rewind COMMAND netplay_rewind_tests "${KEGA_TEST_CORE}")
        add_test(NAME netplay_achievement_rollback COMMAND netplay_achievement_rollback_tests "${KEGA_TEST_CORE}")
        add_test(NAME core_integration COMMAND core_integration_tests "${KEGA_TEST_CORE}")
        add_test(NAME md_controller_ports COMMAND core_integration_tests "${KEGA_TEST_CORE}" --controller-ports)
        add_test(NAME firecore_host COMMAND firecore_host_tests "${KEGA_TEST_CORE}")
        add_test(NAME firecore_bank COMMAND firecore_bank_tests "${KEGA_TEST_CORE}")
        add_test(NAME firecore_debug_video COMMAND debug_controls_tests "${KEGA_TEST_CORE}" --firecore-video)
        add_test(NAME multitap_hardware COMMAND multitap_tests "${KEGA_TEST_CORE}")
        add_test(NAME controller_devices_hardware COMMAND controller_devices_tests "${KEGA_TEST_CORE}")
        add_test(NAME sms_rewind_hardware COMMAND sms_rewind_tests "${KEGA_TEST_CORE}")
        add_test(NAME session_tests COMMAND session_tests "${KEGA_TEST_CORE}")
        add_test(NAME sprite_ownership_session COMMAND session_tests "${KEGA_TEST_CORE}" --sprite-ownership)
        add_test(NAME frame_back_session COMMAND session_tests "${KEGA_TEST_CORE}" --frame-back)
        add_test(NAME rewind_audio_session COMMAND session_tests "${KEGA_TEST_CORE}" --rewind-audio)
        add_test(NAME rewind_reset_session COMMAND session_tests "${KEGA_TEST_CORE}" --rewind-resets)
        add_test(NAME controller_ports_session COMMAND session_tests "${KEGA_TEST_CORE}" --controller-ports)
        add_test(NAME fast_forward_session COMMAND session_tests "${KEGA_TEST_CORE}" --fast-forward)
        add_test(NAME input_display_session COMMAND session_tests "${KEGA_TEST_CORE}" --input-display)
        add_test(NAME run_timer_session COMMAND session_tests "${KEGA_TEST_CORE}" --run-timer)
        add_test(NAME game_speed_session COMMAND session_tests "${KEGA_TEST_CORE}" --game-speed)
        set_tests_properties(sprite_ownership_session PROPERTIES TIMEOUT 30)
        add_test(NAME achievement_loading COMMAND session_tests "${KEGA_TEST_CORE}" --achievements-loading)
        set_tests_properties(achievement_loading PROPERTIES TIMEOUT 30)
    endif()
endif()
if(NOT ANDROID)
install(TARGETS KegaRefusion RUNTIME DESTINATION .)
install(DIRECTORY languages DESTINATION .)
install(DIRECTORY assets/shaders/examples/ DESTINATION shaders)
endif()

if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/app.ico")
    enable_language(RC)
    configure_file(cmake/windows-icon.rc.in ${CMAKE_BINARY_DIR}/windows-icon.rc @ONLY)
    set_source_files_properties(${CMAKE_BINARY_DIR}/windows-icon.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/app.ico")
    target_sources(KegaRefusion PRIVATE ${CMAKE_BINARY_DIR}/windows-icon.rc)
endif()

# Tiny menu samples belong to the output/UI, never to the emulation core.
foreach(target KegaRefusion video_ui_tests debug_menu_tests audio_output_tests audio_load_probe)
    if(TARGET ${target} AND NOT ANDROID)
        target_sources(${target} PRIVATE assets/menu-sounds.qrc)
    endif()
endforeach()
