# 猫が鳴くファンアプリ（skjar-neko）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む。キーボードモードで動く（RP2040 と UART で話す）ので、タッチ UI と共有する
# link.c と serial_port.c も software/common/src/ から使う（SKJAR_COMMON_DIR）。耳があるので mic.c も。

add_executable(skjar-neko
    src/neko_main.c
    src/room.c
    src/kitten.c
    src/cat_sound.c
    src/ears.c
    ${SKJAR_COMMON_DIR}/src/mic.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/link.c
    ${SKJAR_COMMON_DIR}/src/serial_port.c)
target_include_directories(skjar-neko PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-neko PRIVATE -Wall -Wextra)
endif()
target_link_libraries(skjar-neko PRIVATE lvgl::lvgl)
if(NOT WIN32)
    target_link_libraries(skjar-neko PRIVATE m)
endif()
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-neko PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-neko RUNTIME DESTINATION bin)

# 耳（ears.c）のテスト：作った音を聞かせて、聞き分けた結果を確かめる
add_executable(ears-test tests/ears_test.c src/ears.c)
if(NOT WIN32)
    target_link_libraries(ears-test PRIVATE m)
endif()
add_test(NAME ears COMMAND ears-test)
