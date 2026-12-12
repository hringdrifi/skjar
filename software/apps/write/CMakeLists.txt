# ワープロのアプリ（skjar-write）。単独ではビルドしない：software/CMakeLists.txt が LVGL を用意して、
# このフォルダを取り込む（CM0 で LVGL を 1 回だけコンパイルするため）。
# タッチ UI やほかのアプリと共有するコード（platform.c、settings.c、keys_source.c）と lv_conf.h は
# software/common/ にある（SKJAR_COMMON_DIR）。

# 中身（LVGL を使わない。テストでも使う）
set(SKJAR_WRITE_CORE
    src/text.c
    src/markdown.c
    src/romaji.c
    src/dict.c
    src/kkc.c
    src/files.c)

add_executable(skjar-write
    src/write_main.c
    src/editor.c
    src/layout.c
    ${SKJAR_WRITE_CORE}
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/platform.c
    ${SKJAR_COMMON_DIR}/src/settings.c)
target_include_directories(skjar-write PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-write PRIVATE -Wall -Wextra)
endif()
target_link_libraries(skjar-write PRIVATE lvgl::lvgl)
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-write PRIVATE user32 gdi32 winmm)
endif()
install(TARGETS skjar-write RUNTIME DESTINATION bin)

# 中身のテスト（ctest で走らせる）
add_executable(write-test tests/write_test.c ${SKJAR_WRITE_CORE})
if(NOT MSVC)
    target_compile_options(write-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME write COMMAND write-test)

# Linux ではヘッダーがあれば Anthy 対応を組み込む。実行時のライブラリは dlopen で探す。
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_path(ANTHY_INCLUDE_DIR anthy/anthy.h)
    if(ANTHY_INCLUDE_DIR)
        add_executable(write-anthy-test tests/anthy_test.c ${SKJAR_WRITE_CORE})
        foreach(target skjar-write write-anthy-test)
            target_sources(${target} PRIVATE src/anthy_backend.c)
            target_include_directories(${target} PRIVATE ${ANTHY_INCLUDE_DIR})
            target_compile_definitions(${target} PRIVATE WRITE_ANTHY=1)
            target_link_libraries(${target} PRIVATE ${CMAKE_DL_LIBS})
        endforeach()
        add_test(NAME write-anthy COMMAND write-anthy-test)
        set_tests_properties(write-anthy PROPERTIES SKIP_RETURN_CODE 77
            ENVIRONMENT "HOME=${CMAKE_CURRENT_BINARY_DIR}/anthy-home")
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/anthy-home")
    else()
        message(STATUS "Write: no anthy/anthy.h (libanthy-dev), using SKK only")
    endif()
endif()
