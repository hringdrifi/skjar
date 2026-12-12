find_package(Threads REQUIRED)

add_executable(skjar-morse
    src/main.c src/morse.c
    ${SKJAR_COMMON_DIR}/src/audio_out.c
    ${SKJAR_COMMON_DIR}/src/keys_source.c
    ${SKJAR_COMMON_DIR}/src/link.c
    ${SKJAR_COMMON_DIR}/src/serial_port.c
    ${SKJAR_COMMON_DIR}/src/mic.c
    ${SKJAR_COMMON_DIR}/src/platform.c)
target_include_directories(skjar-morse PRIVATE ${SKJAR_COMMON_DIR}/src)
if(NOT MSVC)
    target_compile_options(skjar-morse PRIVATE -Wall -Wextra)
    target_link_libraries(skjar-morse PRIVATE m)
endif()
target_link_libraries(skjar-morse PRIVATE lvgl::lvgl Threads::Threads)
if(WIN32)
    target_link_libraries(skjar-morse PRIVATE winmm)
endif()
if(SKJAR_UI_BACKEND STREQUAL "windows")
    target_link_libraries(skjar-morse PRIVATE user32 gdi32)
endif()
install(TARGETS skjar-morse RUNTIME DESTINATION bin)
add_executable(morse-test tests/morse_test.c src/morse.c)
if(NOT MSVC)
    target_link_libraries(morse-test PRIVATE m)
endif()
add_test(NAME morse COMMAND morse-test)
