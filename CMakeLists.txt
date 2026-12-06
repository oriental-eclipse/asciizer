cmake_minimum_required(VERSION 3.16)
project(asciizer VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(ASCIIZER_SOURCES
    src/main.c
    src/cli.c
    src/third_party_impl.c
    src/image.c
    src/ascii.c
    src/asca_format.c
    src/rasterizer.c
    src/bmp_writer.c
    src/gif_writer.c
    src/media_io.c
    src/player.c
)

if(WIN32)
    list(APPEND ASCIIZER_SOURCES src/platform_win32.c)
else()
    list(APPEND ASCIIZER_SOURCES src/platform_posix.c)
endif()

add_executable(asciizer ${ASCIIZER_SOURCES})

target_include_directories(asciizer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

if(MSVC)
    target_compile_options(asciizer PRIVATE /W4 /WX /permissive- /D_CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(asciizer PRIVATE
        -Wall -Wextra -Wpedantic -Wshadow -Werror
    )
endif()

if(WIN32)
    target_link_libraries(asciizer PRIVATE winmm)
    if(MINGW)
        target_link_options(asciizer PRIVATE -static -static-libgcc)
    endif()
else()
    target_link_libraries(asciizer PRIVATE m)
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        target_compile_options(asciizer PRIVATE -g -O0 -fsanitize=address,undefined)
        target_link_options(asciizer PRIVATE -fsanitize=address,undefined)
    endif()
endif()