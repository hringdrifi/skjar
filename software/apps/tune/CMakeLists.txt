# 楽器のチューナー（skjar-tune）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# 共有のコード（platform.c、settings.c、keys_source.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-tune
    src/tune_main.c
    src/tune_view.c
    src/pitch.c
    src/mic.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-tune PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-tune PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-tune PRIVATE m)
endif()
target_link_libraries(skjar-tune PRIVATE lvgl::lvgl)
if(WIN32)
    target_link_libraries(skjar-tune PRIVATE winmm)
endif()
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-tune PRIVATE user32 gdi32)
endif()
install(TARGETS skjar-tune RUNTIME DESTINATION bin)

# 音の高さの測り方と音名（ctest で走らせる）
add_executable(pitch-test tests/pitch_test.c src/pitch.c)
if(NOT MSVC)
    target_compile_options(pitch-test PRIVATE -Wall -Wextra)
    target_link_libraries(pitch-test PRIVATE m)
endif()
add_test(NAME pitch COMMAND pitch-test)
