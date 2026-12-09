# 騒音計（skjar-noise）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む。共有のコード（platform.c、keys_source.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-noise
    src/noise_main.c
    src/noise_view.c
    src/level.c
    src/mic.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c)
target_include_directories(skjar-noise PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-noise PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-noise PRIVATE m)
endif()
target_link_libraries(skjar-noise PRIVATE lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-noise PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-noise RUNTIME DESTINATION bin)

# 周波数の重み、94 dB の較正、Fast / Slow、最大・最小・Leq（ctest で走らせる）
add_executable(level-test tests/level_test.c src/level.c)
if(NOT MSVC)
    target_compile_options(level-test PRIVATE -Wall -Wextra)
    target_link_libraries(level-test PRIVATE m)
endif()
add_test(NAME level COMMAND level-test)
