# Wi-Fi の接続先を変えるアプリ（skjar-wifi。タッチ UI の System タブから起動する）。単独ではビルドしない：
# software/CMakeLists.txt が LVGL を用意して、このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# 共有のコード（platform.c、keys_source.c、設定の settings.c、見た目の skin.c・fonts.c・background.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-wifi
    src/wifi_main.c
    src/wifi_view.c
    src/wifi.c
    src/nmparse.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c
    ${SKJAR_COMMON_DIR}/src/skin.c
    ${SKJAR_COMMON_DIR}/src/fonts.c
    ${SKJAR_COMMON_DIR}/src/background.c)
target_include_directories(skjar-wifi PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-wifi PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-wifi PRIVATE m)
endif()
target_link_libraries(skjar-wifi PRIVATE lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-wifi PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-wifi RUNTIME DESTINATION bin)

# nmcli の出力を読む部分と、にせものの nmcli を通した手順（ctest で走らせる）
add_executable(wifi-test tests/wifi_test.c src/nmparse.c src/wifi.c ${SKJAR_COMMON_DIR}/src/platform.c)
target_include_directories(wifi-test PRIVATE src ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(wifi-test PRIVATE -Wall -Wextra)
endif()
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(wifi-test PRIVATE winmm)
endif()
add_test(NAME wifi COMMAND wifi-test)
