# グルーブボックス（skjar-loop）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# 共有のコード（platform.c、settings.c、keys_source.c、mic.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

find_package(Threads REQUIRED)

add_executable(skjar-loop
    src/loop_main.c
    src/loop_view.c
    src/loop_leds.c
    src/engine.c
    src/effects.c
    src/pattern_edit.c
    src/project.c
    src/sample.c
    ${SKJAR_COMMON_DIR}/src/audio_out.c
    src/midi_out.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/link.c
    ${SKJAR_COMMON_DIR}/src/serial_port.c
    ${SKJAR_COMMON_DIR}/src/mic.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-loop PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-loop PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-loop PRIVATE m)
endif()
target_link_libraries(skjar-loop PRIVATE lvgl::lvgl Threads::Threads)
if(WIN32)
    target_link_libraries(skjar-loop PRIVATE winmm)
endif()
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-loop PRIVATE user32 gdi32)
endif()
install(TARGETS skjar-loop RUNTIME DESTINATION bin)

# エンジン（ステップの位置、スウィング、リミッター）、プロジェクトの保存、.wav（ctest で走らせる）
add_executable(loop-test tests/loop_test.c src/engine.c src/effects.c src/pattern_edit.c src/project.c src/sample.c src/loop_leds.c)
if(NOT MSVC)
    target_compile_options(loop-test PRIVATE -Wall -Wextra)
    target_link_libraries(loop-test PRIVATE m)
endif()
add_test(NAME loop COMMAND loop-test)
