# ドット絵のローグライク（skjar-rogue）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# 共有のコード（audio_out.c、platform.c、settings.c、keys_source.c）と lv_conf.h は software/common/ にある（SKJAR_COMMON_DIR）。

find_package(Threads REQUIRED)

add_executable(skjar-rogue
    src/rogue_main.c
    src/rogue_view.c
    src/game.c
    src/sprites.c
    src/sound.c
    ${SKJAR_COMMON_DIR}/src/audio_out.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-rogue PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-rogue PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-rogue PRIVATE m)
endif()
target_link_libraries(skjar-rogue PRIVATE lvgl::lvgl Threads::Threads)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-rogue PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-rogue RUNTIME DESTINATION bin)

# 階がつながっていること、見通し、持ち物、でたらめに遊んでも壊れないこと（ctest で走らせる）
add_executable(rogue-test tests/rogue_test.c src/game.c)
if(NOT MSVC)
    target_compile_options(rogue-test PRIVATE -Wall -Wextra)
    target_link_libraries(rogue-test PRIVATE m)
endif()
add_test(NAME rogue COMMAND rogue-test)

# 効果音の波形と、重ねて鳴らすところ（音は鳴らさない）
add_executable(rogue-sound-test tests/sound_test.c src/sound.c ${SKJAR_COMMON_DIR}/src/audio_out.c)
target_include_directories(rogue-sound-test PRIVATE ${SKJAR_COMMON_DIR}/src)
target_link_libraries(rogue-sound-test PRIVATE Threads::Threads)
if(NOT MSVC)
    target_compile_options(rogue-sound-test PRIVATE -Wall -Wextra)
    target_link_libraries(rogue-sound-test PRIVATE m)
endif()
if(WIN32)
    target_link_libraries(rogue-sound-test PRIVATE winmm)
endif()
add_test(NAME rogue-sound COMMAND rogue-sound-test)
