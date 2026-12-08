cmake_minimum_required(VERSION 3.20)
project(printer_ui_preview C)
set(CMAKE_C_STANDARD 11)

get_filename_component(FIRMWARE "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
file(GLOB_RECURSE LVGL CONFIGURE_DEPENDS "${FIRMWARE}/ThirdParty/lvgl/src/*.c")
file(GLOB FONTS CONFIGURE_DEPENDS "${FIRMWARE}/Core/Src/fonts/*.c")

add_executable(printer_ui_preview main.c ${LVGL} ${FONTS}
    "${FIRMWARE}/Core/Src/printer_link.c"
    "${FIRMWARE}/Core/Src/printer_fonts.c"
    "${FIRMWARE}/Core/Src/printer_art.c"
    "${FIRMWARE}/Core/Src/printer_ui.c"
    "${FIRMWARE}/Core/Src/printer_ui_mock.c")
target_compile_definitions(printer_ui_preview PRIVATE LV_CONF_INCLUDE_SIMPLE UNICODE _UNICODE)
target_include_directories(printer_ui_preview PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${FIRMWARE}/Core/Inc"
    "${FIRMWARE}/ThirdParty/lvgl")
target_link_libraries(printer_ui_preview PRIVATE user32 gdi32 imm32)
