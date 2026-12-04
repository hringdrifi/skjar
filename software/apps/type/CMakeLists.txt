# 打鍵練習のアプリ（skjar-type）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# タッチ UI やほかのアプリと共有するコード（platform.c、settings.c、keys_source.c）と lv_conf.h は
# software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-type
    src/type_main.c
    src/practice.c
    src/typetest.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-type PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-type PRIVATE -Wall -Wextra)
endif()
target_link_libraries(skjar-type PRIVATE lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-type PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-type RUNTIME DESTINATION bin)

# 採点のテスト（ctest で走らせる）
add_executable(typetest-test tests/typetest_test.c src/typetest.c)
if(NOT MSVC)
    target_compile_options(typetest-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME typetest COMMAND typetest-test)
