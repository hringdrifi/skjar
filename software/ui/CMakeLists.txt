# タッチ UI（skjar-ui）とそのテスト。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む。アプリと共有するコード（platform.c、settings.c、link.c、serial_port.c、見た目の skin.c・fonts.c・background.c）は software/common/src/ にある
# （SKJAR_COMMON_DIR）。
if(NOT TARGET lvgl)
    message(FATAL_ERROR "Build from software/ (cmake -S software), not from software/ui/")
endif()

set(SKJAR_MUSE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../apps/muse/src)
add_executable(skjar-ui
    src/main.c
    src/ui.c
    src/applist.c
    ${SKJAR_COMMON_DIR}/src/link.c
    ${SKJAR_COMMON_DIR}/src/serial_port.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    src/trackpad.c
    src/keytap.c
    src/touch_source.c
    src/keylabel.c
    src/keysound.c
    src/icons.c
    ${SKJAR_COMMON_DIR}/src/background.c
    ${SKJAR_COMMON_DIR}/src/skin.c
    ${SKJAR_COMMON_DIR}/src/fonts.c
    src/movie.c
    src/music.c
    src/music_player.c
    ${SKJAR_COMMON_DIR}/src/settings.c
    src/sysinfo.c
    src/backlight.c
    src/widgets.c
    src/muse_strip.c
    # Deck タブ（PC の側は ../deck/bridge/）
    src/deck.c
    src/deck_view.c
    src/deck_model.c
    src/deck_proto.c
    src/deck_cache.c
    src/wifi_fetch.c
    src/sha256.c
    # Widget strip の Muse は、skjar-muse のつなぐ側をそのまま使う
    ${SKJAR_MUSE_DIR}/muse_link.c
    ${SKJAR_MUSE_DIR}/muse_proc.c
    ${SKJAR_MUSE_DIR}/voice.c
    ${SKJAR_MUSE_DIR}/pcm.c
    ${SKJAR_MUSE_DIR}/road.c
    ${SKJAR_COMMON_DIR}/src/mic.c
    src/recorder.c
    src/about.c)
target_include_directories(skjar-ui PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-ui PRIVATE -Wall -Wextra)
endif()
if(SKJAR_UI_BACKEND STREQUAL "fbdev")
    # 実機：DRM / KMS のページフリップ（カーネルのヘッダだけを使う。libdrm は要らない）
    target_sources(skjar-ui PRIVATE src/display_drm.c)
endif()
target_link_libraries(skjar-ui PRIVATE lvgl::lvgl)
if(NOT WIN32)
    target_link_libraries(skjar-ui PRIVATE m)
endif()
if(SKJAR_UI_BACKEND STREQUAL "windows")
    # コンソールのアプリのまま（ログが見える）、Win32 の窓を開く
    target_link_libraries(skjar-ui PRIVATE user32 gdi32 winmm ws2_32)
endif()

install(TARGETS skjar-ui RUNTIME DESTINATION bin)

# UART の行の組み立てと読み取りのテスト（ctest で走らせる）
add_executable(link-test tests/link_test.c ${SKJAR_COMMON_DIR}/src/link.c ${SKJAR_COMMON_DIR}/src/serial_port.c ${SKJAR_COMMON_DIR}/src/platform.c)
target_include_directories(link-test PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(link-test PRIVATE -Wall -Wextra)
endif()
if(WIN32)
    target_link_libraries(link-test PRIVATE winmm)   # platform.c の PlaySound
endif()
add_test(NAME link COMMAND link-test)

add_executable(trackpad-test tests/trackpad_test.c src/trackpad.c)
if(NOT MSVC)
    target_compile_options(trackpad-test PRIVATE -Wall -Wextra)
endif()
if(NOT WIN32)
    target_link_libraries(trackpad-test PRIVATE m)
endif()
add_test(NAME trackpad COMMAND trackpad-test)

add_executable(keytap-test tests/keytap_test.c src/keytap.c)
if(NOT MSVC)
    target_compile_options(keytap-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME keytap COMMAND keytap-test)

# 音楽の曲の並びと状態のテスト（鳴らす側 music_player.c は、テストの中のにせものに差し替える）
add_executable(music-test tests/music_test.c src/music.c)
if(NOT MSVC)
    target_compile_options(music-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME music COMMAND music-test)

# キーの音を作るところのテスト（鳴らす側 platform.c は、テストの中のにせものに差し替える）
add_executable(keysound-test tests/keysound_test.c src/keysound.c)
target_include_directories(keysound-test PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(keysound-test PRIVATE -Wall -Wextra)
endif()
if(NOT WIN32)
    target_link_libraries(keysound-test PRIVATE m)
endif()
add_test(NAME keysound COMMAND keysound-test)

# Deck タブの通信、画像の受け取り、置き場のテスト
add_executable(deck-test tests/deck_test.c src/deck_model.c src/deck_proto.c src/deck_cache.c src/wifi_fetch.c src/sha256.c)
if(NOT MSVC)
    target_compile_options(deck-test PRIVATE -Wall -Wextra)
endif()
if(WIN32)
    target_link_libraries(deck-test PRIVATE ws2_32)
endif()
add_test(NAME deck COMMAND deck-test)

add_executable(applist-test tests/applist_test.c src/applist.c)
if(NOT MSVC)
    target_compile_options(applist-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME applist COMMAND applist-test)

add_executable(keylabel-test tests/keylabel_test.c src/keylabel.c)
target_link_libraries(keylabel-test PRIVATE lvgl::lvgl)
add_test(NAME keylabel COMMAND keylabel-test)

