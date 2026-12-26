cmake_minimum_required(VERSION 3.20)
project(throwdice_webgl_project VERSION 0.1.0 LANGUAGES C CXX)

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "web-webgl/CMakeLists.txt is an Emscripten-only WebGL2 build project. Run via emcmake cmake.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

get_filename_component(THROWDICE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# Safari 15.2+ / older iPad & legacy browser compatible flags:
# - Omit -msimd128 (WASM SIMD requires Safari 16.4+)
# - Single-threaded (no -pthread / SharedArrayBuffer / COOP-COEP requirement)
# - Size-optimized (-Oz -flto -fno-exceptions -fno-rtti)
add_compile_options(-Wall -Wextra -Oz -flto -fno-exceptions -fno-rtti)
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)

# 1. ThrowDice Core Library + Isolated WebGL2 Backend
add_library(throwdice_webgl_core STATIC
    ${THROWDICE_ROOT}/src/audio/audio_foley.cpp
    ${THROWDICE_ROOT}/src/config/table_config.cpp
    ${THROWDICE_ROOT}/src/ui/batch_renderer_2d.cpp
    ${THROWDICE_ROOT}/src/ui/glyph/vector_font.cpp
    ${THROWDICE_ROOT}/src/render/procedural_background.cpp
    ${THROWDICE_ROOT}/src/input/multi_touch.cpp
    ${THROWDICE_ROOT}/src/physics/dice_physics.cpp
    ${THROWDICE_ROOT}/src/render/dice_renderer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/webgl_batch_backend.cpp
)
target_include_directories(throwdice_webgl_core PUBLIC
    ${THROWDICE_ROOT}/include
    ${THROWDICE_ROOT}/third_party/miniaudio
    ${THROWDICE_ROOT}/third_party/glfw/include
)
target_compile_definitions(throwdice_webgl_core PUBLIC EATS_ENABLE_WEBGL2)

# 2. Main ThrowDice WebGL2 Executable
add_executable(throwdice_webgl ${THROWDICE_ROOT}/src/main.cpp)
target_compile_definitions(throwdice_webgl PRIVATE NDEBUG EATS_ENABLE_WEBGL2)
target_link_libraries(throwdice_webgl PRIVATE throwdice_webgl_core)

set_target_properties(throwdice_webgl PROPERTIES
    OUTPUT_NAME "throwdice_webgl"
    SUFFIX ".html"
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/index.html"
)

target_link_options(throwdice_webgl PRIVATE
    "-Oz"
    "-flto"
    "-sFILESYSTEM=0"
    "-sUSE_WEBGL2=1"
    "-sFULL_ES3=1"
    "-sMAX_WEBGL_VERSION=2"
    "-sMIN_WEBGL_VERSION=2"
    "-sUSE_GLFW=3"
    "-sALLOW_MEMORY_GROWTH=1"
    "-sINITIAL_MEMORY=33554432"
    "--shell-file" "${CMAKE_CURRENT_SOURCE_DIR}/index.html"
)

add_custom_command(TARGET throwdice_webgl POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_BINARY_DIR}/throwdice_webgl.html"
        "${CMAKE_BINARY_DIR}/index.html"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${THROWDICE_ROOT}/web/manifest.json"
        "${CMAKE_BINARY_DIR}/manifest.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${THROWDICE_ROOT}/web/icon.svg"
        "${CMAKE_BINARY_DIR}/icon.svg"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${THROWDICE_ROOT}/web/icon-192.png"
        "${CMAKE_BINARY_DIR}/icon-192.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${THROWDICE_ROOT}/web/icon-512.png"
        "${CMAKE_BINARY_DIR}/icon-512.png"
    COMMENT "Copying PWA manifest, icons, and index.html to WebGL2 output directory"
)
