# sharp-memory-lcd-driver — a small, MCU-independent C driver for Sharp memory LCDs.
cmake_minimum_required(VERSION 3.13)
project(sharp_memory_lcd_driver C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# The library: pure C, no platform dependencies. Add it to your firmware and implement the
# mip_bus_t callbacks for your SPI (or PIO, or bit-banged) bus; see README.md and examples/.
add_library(mip_lcd STATIC src/mip_lcd.c)
target_include_directories(mip_lcd PUBLIC include)

# Host unit test (frame format, rotations, changed lines, VCOM) against a fake bus. Opt out
# with -DMIP_LCD_BUILD_TESTS=OFF.
option(MIP_LCD_BUILD_TESTS "Build the host unit test" ON)
if(MIP_LCD_BUILD_TESTS)
    enable_testing()
    add_executable(test_mip_lcd test/test_mip_lcd.c)
    target_link_libraries(test_mip_lcd PRIVATE mip_lcd)
    target_include_directories(test_mip_lcd PRIVATE test)
    if(NOT MSVC)
        target_compile_options(test_mip_lcd PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME test_mip_lcd COMMAND test_mip_lcd)
endif()
