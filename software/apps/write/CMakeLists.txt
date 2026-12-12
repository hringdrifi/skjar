# ワープロのアプリ（skjar-write）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# タッチ UI やほかのアプリと共有するコード（platform.c、settings.c、keys_source.c）と lv_conf.h は
# software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-write
    src/write_main.c
    src/editor.c
    src/layout.c
    src/markdown.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-write PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-write PRIVATE -Wall -Wextra)
endif()
target_link_libraries(skjar-write PRIVATE skjar-ime lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-write PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-write RUNTIME DESTINATION bin)

# 中身のテスト（ctest で走らせる）
add_executable(write-test tests/write_test.c src/markdown.c)
if(NOT MSVC)
    target_compile_options(write-test PRIVATE -Wall -Wextra)
endif()
target_link_libraries(write-test PRIVATE skjar-ime)
add_test(NAME write COMMAND write-test)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ANTHY_INCLUDE_DIR)
    add_executable(write-anthy-test tests/anthy_test.c)
    target_link_libraries(write-anthy-test PRIVATE skjar-ime)
    add_test(NAME write-anthy COMMAND write-anthy-test)
    set_tests_properties(write-anthy PROPERTIES SKIP_RETURN_CODE 77
        ENVIRONMENT "HOME=${CMAKE_CURRENT_BINARY_DIR}/anthy-home")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/anthy-home")
endif()
