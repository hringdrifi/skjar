# skjar-term：ターミナル（コンソールか Apps タブから起動する、別の実行ファイル。src/term_main.c。README.md）。
#
# 単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、このフォルダを取り込む
# （CM0 で LVGL を 1 回だけコンパイルするため）。
# タッチ UI やほかのアプリと共有するコード（platform.c、settings.c、keys_source.c、Look の色の skin.c と
# fonts.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-term
    src/term_main.c
    src/term_view.c
    src/vt.c
    src/pty.c
    src/hosts.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c
    ${SKJAR_COMMON_DIR}/src/skin.c
    ${SKJAR_COMMON_DIR}/src/fonts.c)
target_include_directories(skjar-term PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-term PRIVATE -Wall -Wextra)
endif()
target_link_libraries(skjar-term PRIVATE lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-term PRIVATE user32 gdi32 winmm)
else()
    target_link_libraries(skjar-term PRIVATE util)     # forkpty
endif()
install(TARGETS skjar-term RUNTIME DESTINATION bin)

# 端末の画面（エスケープシーケンスの読み取り、全角の字、スクロール）のテスト
add_executable(vt-test tests/vt_test.c src/vt.c)
if(NOT MSVC)
    target_compile_options(vt-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME vt COMMAND vt-test)
