cmake_minimum_required(VERSION 3.16)
project(mood_doom LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(SDL2 REQUIRED)

add_executable(mood_doom
    src/main.cpp
    src/wad/wad.cpp
    src/wad/doom_assets.cpp
    src/world/map_loader.cpp
    src/world/procedural_map.cpp
    src/render/framebuffer.cpp
    src/render/renderer.cpp
    src/render/automap.cpp
    src/render/hud.cpp
    src/sound/mixer.cpp
    src/sound/mus_parser.cpp
    src/sound/music.cpp
    src/sound/music_backends.cpp
    src/game/game.cpp
    src/platform/sdl_platform.cpp
)

target_include_directories(mood_doom PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(mood_doom PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -O2>
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /O2>
)

if(TARGET SDL2::SDL2)
    target_link_libraries(mood_doom PRIVATE SDL2::SDL2)
    if(TARGET SDL2::SDL2main)
        target_link_libraries(mood_doom PRIVATE SDL2::SDL2main)
    endif()
else()
    target_include_directories(mood_doom PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(mood_doom PRIVATE ${SDL2_LIBRARIES})
endif()
