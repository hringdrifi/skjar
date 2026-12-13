# Port B を DRP にする常駐プログラム（skjar-drp。サイバーデッキモードの間、systemd が動かす：
# software/os/systemd/skjar-drp.service）。画面は持たず、LVGL も使わない。i2c-dev を使うので Linux だけ。
# software/CMakeLists.txt が、このフォルダを取り込む。

# レジスタの計算と送る行（どの OS でも ctest で走らせる）
add_executable(tusb320-test
    tests/tusb320_test.c
    src/tusb320.c
    ${SKJAR_COMMON_DIR}/src/link.c
    ${SKJAR_COMMON_DIR}/src/serial_port.c
    ${SKJAR_COMMON_DIR}/src/platform.c)
target_include_directories(tusb320-test PRIVATE src ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(tusb320-test PRIVATE -Wall -Wextra)
endif()
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(tusb320-test PRIVATE winmm)
endif()
add_test(NAME tusb320 COMMAND tusb320-test)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

add_executable(skjar-drp
    src/drp_main.c
    src/tusb320.c
    ${SKJAR_COMMON_DIR}/src/link.c
    ${SKJAR_COMMON_DIR}/src/serial_port.c
    ${SKJAR_COMMON_DIR}/src/platform.c)
target_include_directories(skjar-drp PRIVATE src ${SKJAR_COMMON_DIR}/src)
target_compile_options(skjar-drp PRIVATE -Wall -Wextra)
install(TARGETS skjar-drp RUNTIME DESTINATION bin)
