# CM0 側のソフトウェアのビルド：タッチ UI（ui/）と、コンソールから起動するアプリ（apps/<名前>/）。
# LVGL をここで 1 回だけ用意して、それぞれのフォルダを取り込む（CM0 で LVGL を何度もコンパイルしないため）。
#
#     cmake -B build -DCMAKE_BUILD_TYPE=Release
#     cmake --build build -j4
#     sudo cmake --install build --prefix /usr/local
cmake_minimum_required(VERSION 3.16)
project(skjar C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# 描画先：fbdev（実機）、sdl（Linux / WSL の窓）、windows（Windows の窓）。common/lv_conf.h も参照
if(WIN32)
    set(SKJAR_UI_BACKEND "windows" CACHE STRING "Display backend: fbdev, sdl or windows")
else()
    set(SKJAR_UI_BACKEND "fbdev" CACHE STRING "Display backend: fbdev, sdl or windows")
endif()
set_property(CACHE SKJAR_UI_BACKEND PROPERTY STRINGS fbdev sdl windows)

# LVGL の CMake は、依存ライブラリ（SDL2、libevdev）を CONFIG_LV_USE_* で探す。lv_conf.h とそろえる
set(CONFIG_LV_USE_SDL OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_EVDEV OFF CACHE BOOL "" FORCE)
if(SKJAR_UI_BACKEND STREQUAL "sdl")
    add_compile_definitions(SKJAR_UI_SDL=1)
    set(CONFIG_LV_USE_SDL ON CACHE BOOL "" FORCE)
elseif(SKJAR_UI_BACKEND STREQUAL "windows")
    add_compile_definitions(SKJAR_UI_WINDOWS=1)
elseif(SKJAR_UI_BACKEND STREQUAL "fbdev")
    add_compile_definitions(SKJAR_UI_FBDEV=1)
    set(CONFIG_LV_USE_EVDEV ON CACHE BOOL "" FORCE)
else()
    message(FATAL_ERROR "SKJAR_UI_BACKEND must be fbdev, sdl or windows")
endif()

# タッチ UI とアプリが共有するコード（common/src/）と、LVGL の設定（common/lv_conf.h）
set(SKJAR_COMMON_DIR ${CMAKE_CURRENT_SOURCE_DIR}/common)

# 実行ファイルは、ビルドのフォルダの直下にまとめる（build/skjar-ui、build/skjar-<名前>）
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG OFF CACHE BOOL "" FORCE)
set(LV_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
set(LV_FETCH_DEPENDENCIES OFF CACHE BOOL "" FORCE)
set(LV_BUILD_CONF_PATH "${SKJAR_COMMON_DIR}/lv_conf.h" CACHE PATH "" FORCE)

include(FetchContent)
FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG        v9.6.0
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(lvgl)

enable_testing()

add_subdirectory(ui)

# Write・Agent・Muse のかな漢字変換。ローマ字・SKK は Windows でも使用する。
set(IME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/apps/write/src")
add_library(skjar-ime STATIC
    ${IME_DIR}/romaji.c ${IME_DIR}/kkc.c ${IME_DIR}/dict.c ${IME_DIR}/text.c ${IME_DIR}/files.c)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_path(ANTHY_INCLUDE_DIR anthy/anthy.h)
    if(ANTHY_INCLUDE_DIR)
        target_sources(skjar-ime PRIVATE ${IME_DIR}/anthy_backend.c)
        target_include_directories(skjar-ime PRIVATE ${ANTHY_INCLUDE_DIR})
        target_compile_definitions(skjar-ime PRIVATE WRITE_ANTHY=1)
        target_link_libraries(skjar-ime PRIVATE ${CMAKE_DL_LIBS})
    else()
        message(STATUS "Write / Agent / Muse: install libanthy-dev to enable Anthy. Using SKK only.")
    endif()
endif()
if(NOT MSVC)
    target_compile_options(skjar-ime PRIVATE -Wall -Wextra)
endif()

# アプリ：apps/<名前>/ に CMakeLists.txt があれば取り込む（実行ファイルとテストは、アプリの側で決める）。
# CMakeLists.txt のないフォルダ（LVGL を使わず、自分でビルドする apps/doom/ など）は取り込まない
file(GLOB skjar_app_lists RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS apps/*/CMakeLists.txt)
foreach(app_list ${skjar_app_lists})
    get_filename_component(app_dir ${app_list} DIRECTORY)
    add_subdirectory(${app_dir})
endforeach()

# System タブから起動する別アプリ：system/<名前>/（Wi-Fi の skjar-wifi）。Apps タブには出さないので、登録ファイルはない
file(GLOB skjar_system_lists RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS system/*/CMakeLists.txt)
foreach(system_list ${skjar_system_lists})
    get_filename_component(system_dir ${system_list} DIRECTORY)
    add_subdirectory(${system_dir})
endforeach()

# Apps タブの登録ファイル（apps/<名前>/<名前>.app。項目は ui/src/applist.h）：1 つのフォルダに集める。
# ビルドのフォルダでは apps/、インストールでは share/skjar/apps/（skjar-ui がこの順で探す）。
# CMakeLists.txt のない apps/doom/ のものも入れる（skjar-doom が入っていなければ、タブに出ないだけ）
file(GLOB skjar_app_files CONFIGURE_DEPENDS apps/*/*.app apps/*/*.app.png)
foreach(app_file ${skjar_app_files})
    get_filename_component(app_file_name ${app_file} NAME)
    configure_file(${app_file} ${CMAKE_BINARY_DIR}/apps/${app_file_name} COPYONLY)
endforeach()
install(FILES ${skjar_app_files} DESTINATION share/skjar/apps)
