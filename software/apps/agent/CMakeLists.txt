# skjar-agent：Claude Code と Codex を使うアプリ（コンソールから起動する、別の実行ファイル。src/agent_main.c。
# エージェントの本体は PC で動く。README.md）。
#
# 単独ではビルドしない。software/ui/CMakeLists.txt が LVGL を用意してから、このフォルダを取り込む
# （LVGL のビルドを 1 回で済ませるため）。キーの読み取り・時刻・設定は、タッチ UI のソースを使う。
set(SKJAR_UI_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../ui/src)

add_executable(skjar-agent
    src/agent_main.c
    src/agent_view.c
    src/agent_link.c
    src/agent_proc.c
    src/json.c
    ${SKJAR_UI_SRC}/keys_source.c
    ${SKJAR_UI_SRC}/platform.c
    ${SKJAR_UI_SRC}/settings.c)
target_include_directories(skjar-agent PRIVATE ${SKJAR_UI_SRC})
if(NOT MSVC)
    target_compile_options(skjar-agent PRIVATE -Wall -Wextra)
endif()
target_link_libraries(skjar-agent PRIVATE lvgl::lvgl)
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
