# skjar-agent：Claude Code と Codex を使うアプリ（コンソールから起動する、別の実行ファイル。src/agent_main.c。
# エージェントの本体は PC で動く。README.md）。
#
# 単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、このフォルダを取り込む
# （CM0 で LVGL を 1 回だけコンパイルするため）。
# タッチ UI やほかのアプリと共有するコード（platform.c、settings.c、keys_source.c）と lv_conf.h は
# software/common/ にある（SKJAR_COMMON_DIR）。

add_executable(skjar-agent
    src/agent_main.c
    src/agent_view.c
    src/agent_ime.c
    src/agent_link.c
    src/agent_proc.c
    src/json.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-agent PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-agent PRIVATE -Wall -Wextra)
endif()
target_link_libraries(skjar-agent PRIVATE skjar-ime lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-agent PRIVATE user32 gdi32 winmm)
endif()

install(TARGETS skjar-agent RUNTIME DESTINATION bin)

# JSON と、ブリッジからの行の読み取りのテスト（子プロセスは、テストの中のにせもの）
add_executable(agent-link-test tests/agent_link_test.c src/agent_link.c src/json.c)
if(NOT MSVC)
    target_compile_options(agent-link-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME agent-link COMMAND agent-link-test)

if(SKJAR_UI_BACKEND STREQUAL "fbdev")
    add_executable(agent-ime-test tests/agent_ime_test.c src/agent_view.c src/agent_ime.c
                   src/agent_link.c src/json.c)
    target_include_directories(agent-ime-test PRIVATE ${SKJAR_COMMON_DIR}/src)
    target_link_libraries(agent-ime-test PRIVATE skjar-ime lvgl::lvgl)
    add_test(NAME agent-ime COMMAND agent-ime-test)
endif()
