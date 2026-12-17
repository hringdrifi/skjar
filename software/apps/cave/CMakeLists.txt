# 1 ボタンの洞窟のゲーム（skjar-cave）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# 共有のコード（platform.c、settings.c、keys_source.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-cave
    src/cave_main.c
    src/cave_view.c
    src/cave.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-cave PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-cave PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-cave PRIVATE m)
endif()
target_link_libraries(skjar-cave PRIVATE lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-cave PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-cave RUNTIME DESTINATION bin)

# 動き、当たり、自動で通り抜けられるか（ctest で走らせる）
add_executable(cave-test tests/cave_test.c src/cave.c)
if(NOT MSVC)
    target_compile_options(cave-test PRIVATE -Wall -Wextra)
    target_link_libraries(cave-test PRIVATE m)
endif()
add_test(NAME cave COMMAND cave-test)
