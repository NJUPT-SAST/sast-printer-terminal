#此文件从模板自动生成! 请勿更改!
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_VERSION 1)
cmake_minimum_required(VERSION 3.20)

# specify cross-compilers and tools
set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_CXX_COMPILER arm-none-eabi-g++)
set(CMAKE_ASM_COMPILER  arm-none-eabi-gcc)
set(CMAKE_AR arm-none-eabi-ar)
set(CMAKE_OBJCOPY arm-none-eabi-objcopy)
set(CMAKE_OBJDUMP arm-none-eabi-objdump)
set(SIZE arm-none-eabi-size)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# project settings
project(sast_printer_screen_prj C CXX ASM)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_C_STANDARD 11)

# Cortex-M4F hardware floating-point ABI
#add_compile_definitions(ARM_MATH_CM4;ARM_MATH_MATRIX_CHECK;ARM_MATH_ROUNDING)
add_compile_options(-mfloat-abi=hard -mfpu=fpv4-sp-d16)
add_link_options(-mfloat-abi=hard -mfpu=fpv4-sp-d16 --specs=nano.specs --specs=nosys.specs)

add_compile_options(-mcpu=cortex-m4 -mthumb -mthumb-interwork)
add_compile_options(-ffunction-sections -fdata-sections -fno-common -fmessage-length=0)

# uncomment to mitigate c++17 absolute addresses warnings
#set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-register")

# Enable assembler files preprocessing
add_compile_options($<$<COMPILE_LANGUAGE:ASM>:-x$<SEMICOLON>assembler-with-cpp>)

if ("${CMAKE_BUILD_TYPE}" STREQUAL "Release")
    message(STATUS "Speed optimization")
    add_compile_options(-O2)
elseif ("${CMAKE_BUILD_TYPE}" STREQUAL "RelWithDebInfo")
    message(STATUS "Speed optimization with debug info")
    add_compile_options(-O2 -g)
elseif ("${CMAKE_BUILD_TYPE}" STREQUAL "MinSizeRel")
    message(STATUS "Maximum optimization for size")
    add_compile_options(-Os)
else ()
    message(STATUS "Minimal optimization, debug info included")
    add_compile_options(-Og -g)
endif ()

include_directories(Core/Inc Drivers/STM32F4xx_HAL_Driver/Inc Drivers/STM32F4xx_HAL_Driver/Inc/Legacy Drivers/CMSIS/Device/ST/STM32F4xx/Include Drivers/CMSIS/Include ThirdParty/lvgl)
add_compile_definitions(LV_CONF_INCLUDE_SIMPLE)

add_definitions(-DDEBUG -DUSE_HAL_DRIVER -DSTM32F429xx)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "Core/*.c" "Core/*.s" "Drivers/*.c" "ThirdParty/lvgl/src/*.c")

set(LINKER_SCRIPT ${CMAKE_SOURCE_DIR}/STM32F429IGTX_FLASH.ld)

option(STM32_OTA "Build the relocated OTA application and standalone bootloader" OFF)
set(STM32_OTA_VERSION "1" CACHE STRING "Positive integer STM32 OTA release")
add_link_options(-Wl,-gc-sections,--print-memory-usage)
add_link_options(-mcpu=cortex-m4 -mthumb -mthumb-interwork)
if (STM32_OTA)
    if (NOT STM32_OTA_VERSION MATCHES "^[1-9][0-9]*$" OR STM32_OTA_VERSION GREATER 4294967295)
        message(FATAL_ERROR "STM32_OTA_VERSION must be a positive uint32")
    endif()
    set(OTA_BASE_LINKER_SCRIPT ${LINKER_SCRIPT})
    set(OTA_FLASH_ORIGIN 0x08010000)
    set(OTA_FLASH_LENGTH 636K)
    configure_file(Tools/ota/ota_memory.ld.in ota-application.ld @ONLY)
    set(LINKER_SCRIPT ${PROJECT_BINARY_DIR}/ota-application.ld)
endif ()

add_executable(${PROJECT_NAME}.elf ${SOURCES} ${LINKER_SCRIPT})
target_link_options(${PROJECT_NAME}.elf PRIVATE -T ${LINKER_SCRIPT}
    -Wl,-Map=${PROJECT_BINARY_DIR}/${PROJECT_NAME}.map)
if (STM32_OTA)
    set_property(TARGET ${PROJECT_NAME}.elf APPEND PROPERTY LINK_DEPENDS ${OTA_BASE_LINKER_SCRIPT})
    target_compile_definitions(${PROJECT_NAME}.elf PRIVATE
        STM32_OTA STM32_OTA_VERSION=${STM32_OTA_VERSION} USER_VECT_TAB_ADDRESS VECT_TAB_OFFSET=0x10000U)
    set(OTA_FLASH_ORIGIN 0x08000000)
    set(OTA_FLASH_LENGTH 64K)
    configure_file(Tools/ota/ota_memory.ld.in ota-bootloader.ld @ONLY)
    set(HAL_DIR Drivers/STM32F4xx_HAL_Driver/Src)
    add_executable(stm32_ota_bootloader.elf
        Tools/ota/bootloader.c Core/Startup/startup_stm32f429igtx.s
        Core/Src/system_stm32f4xx.c Core/Src/w25q32.c Core/Src/spi.c Core/Src/stm32_ota_store.c
        ${HAL_DIR}/stm32f4xx_hal.c ${HAL_DIR}/stm32f4xx_hal_cortex.c
        ${HAL_DIR}/stm32f4xx_hal_rcc.c ${HAL_DIR}/stm32f4xx_hal_rcc_ex.c
        ${HAL_DIR}/stm32f4xx_hal_gpio.c ${HAL_DIR}/stm32f4xx_hal_spi.c
        ${HAL_DIR}/stm32f4xx_hal_flash.c ${HAL_DIR}/stm32f4xx_hal_flash_ex.c)
    set_property(TARGET stm32_ota_bootloader.elf APPEND PROPERTY LINK_DEPENDS
        ${PROJECT_BINARY_DIR}/ota-bootloader.ld ${OTA_BASE_LINKER_SCRIPT})
    target_compile_options(stm32_ota_bootloader.elf PRIVATE -Os)
    target_link_options(stm32_ota_bootloader.elf PRIVATE -T ${PROJECT_BINARY_DIR}/ota-bootloader.ld
        -Wl,-Map=${PROJECT_BINARY_DIR}/stm32_ota_bootloader.map)
    add_custom_command(TARGET stm32_ota_bootloader.elf POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -Obinary $<TARGET_FILE:stm32_ota_bootloader.elf>
            ${PROJECT_BINARY_DIR}/stm32_ota_bootloader.bin)
endif ()
target_link_libraries(${PROJECT_NAME}.elf PRIVATE m)

set(HEX_FILE ${PROJECT_BINARY_DIR}/${PROJECT_NAME}.hex)
set(BIN_FILE ${PROJECT_BINARY_DIR}/${PROJECT_NAME}.bin)

add_custom_command(TARGET ${PROJECT_NAME}.elf POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -Oihex $<TARGET_FILE:${PROJECT_NAME}.elf> ${HEX_FILE}
        COMMAND ${CMAKE_OBJCOPY} -Obinary $<TARGET_FILE:${PROJECT_NAME}.elf> ${BIN_FILE}
        COMMENT "Building ${HEX_FILE}
Building ${BIN_FILE}")


if (STM32_OTA)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_command(TARGET ${PROJECT_NAME}.elf POST_BUILD
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/Tools/ota/pack_app.py
            ${BIN_FILE} ${STM32_OTA_VERSION} ${PROJECT_BINARY_DIR}/stm32-terminal.ota
        VERBATIM)
endif ()
