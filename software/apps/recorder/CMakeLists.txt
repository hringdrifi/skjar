# 録音のアプリ（skjar-recorder）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# 共有のコード（platform.c、settings.c、keys_source.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-recorder
    src/recorder_main.c
    src/recorder_view.c
    src/mic.c
    src/wav.c
    src/clips.c
    src/level.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-recorder PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-recorder PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-recorder PRIVATE m)
endif()
target_link_libraries(skjar-recorder PRIVATE lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-recorder PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-recorder RUNTIME DESTINATION bin)

# .wav の読み書き、一覧と名前、ゲイン（ctest で走らせる）
add_executable(recorder-test tests/recorder_test.c src/wav.c src/clips.c src/level.c)
if(NOT MSVC)
    target_compile_options(recorder-test PRIVATE -Wall -Wextra)
    target_link_libraries(recorder-test PRIVATE m)
endif()
add_test(NAME recorder COMMAND recorder-test)
