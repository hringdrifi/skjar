# 横スクロールのゲーム（skjar-run）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# 共有のコード（platform.c、settings.c、keys_source.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-run
    src/run_main.c
    src/run_view.c
    src/runner.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-run PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-run PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-run PRIVATE m)
endif()
target_link_libraries(skjar-run PRIVATE lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-run PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-run RUNTIME DESTINATION bin)

# 跳ぶ高さ、当たり、自動で走りきれるか（ctest で走らせる）
add_executable(runner-test tests/runner_test.c src/runner.c)
if(NOT MSVC)
    target_compile_options(runner-test PRIVATE -Wall -Wextra)
    target_link_libraries(runner-test PRIVATE m)
endif()
add_test(NAME runner COMMAND runner-test)
