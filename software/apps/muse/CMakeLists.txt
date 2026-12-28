# skjar-muse：Meta の個人エージェント Muse と話すアプリ（README.md）。
#
# 単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、このフォルダを取り込む。

add_executable(skjar-muse
    src/muse_main.c
    src/muse_view.c
    src/muse_ime.c
    src/stroke.c
    src/road.c
    src/demo.c
    src/muse_link.c
    src/muse_proc.c
    src/voice.c
    src/pcm.c
    ${SKJAR_COMMON_DIR}/src/mic.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-muse PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-muse PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-muse PRIVATE m)
endif()
target_link_libraries(skjar-muse PRIVATE skjar-ime lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-muse PRIVATE user32 gdi32 winmm)
endif()

install(TARGETS skjar-muse RUNTIME DESTINATION bin)
install(PROGRAMS bridge/muse_bridge.py bridge/muse_voice.py DESTINATION lib/skjar)

add_executable(muse-road-test tests/road_test.c src/road.c)
if(NOT MSVC)
    target_compile_options(muse-road-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME muse-road COMMAND muse-road-test)

add_executable(muse-pcm-test tests/pcm_test.c src/pcm.c)
if(NOT MSVC)
    target_compile_options(muse-pcm-test PRIVATE -Wall -Wextra)
    target_link_libraries(muse-pcm-test PRIVATE m)
endif()
add_test(NAME muse-pcm COMMAND muse-pcm-test)

if(SKJAR_UI_BACKEND STREQUAL "fbdev")
    add_executable(muse-ime-test tests/muse_ime_test.c src/muse_view.c src/muse_ime.c src/stroke.c src/road.c)
    target_include_directories(muse-ime-test PRIVATE ${SKJAR_COMMON_DIR}/src)
    target_link_libraries(muse-ime-test PRIVATE skjar-ime lvgl::lvgl m)
    add_test(NAME muse-ime COMMAND muse-ime-test)
endif()
