cmake_minimum_required(VERSION 3.20)
project(throwdice VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

set(THROWDICE_WEB_BACKEND "WebGPU" CACHE STRING "Web rendering backend for Emscripten (WebGPU or WebGL2)")

if(MSVC)
    add_compile_options(/W4 /O2 /permissive- /wd4244 /wd4267 /wd4324 /openmp)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
elseif(EMSCRIPTEN)
    add_compile_options(-Wall -Wextra -O3 -msimd128 -fwasm-exceptions)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    add_compile_options(-Wall -Wextra -O3)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# 1. Bundled GLFW 3.4 Windowing (native desktop)
if(NOT EMSCRIPTEN)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/glfw EXCLUDE_FROM_ALL)
endif()

# 2. Standalone Eatscript Scripting & Host ABI Library (for procedural table themes)
add_library(eats_script STATIC
    src/eatscript/lexer.cpp
    src/eatscript/parser.cpp
    src/eatscript/vm.cpp
    src/eatscript/wgsl_transpiler.cpp
    src/eatscript/transpiler.cpp
    src/eatscript/evaluator.cpp
    src/eatscript/host_abi.cpp
    src/eatscript/stdlib.cpp
    src/eatscript/repl.cpp
    src/eatscript/dispatch_scanner.cpp
)
target_include_directories(eats_script PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 3. EatsTextures Procedural Synthesis Core (Table surfaces, dice PBR)
add_library(eats_proctex_core STATIC
    src/proctex/field_ops.cpp
    src/proctex/proctex_runtime.cpp
    src/proctex/png_io.cpp
)
target_include_directories(eats_proctex_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
)
target_link_libraries(eats_proctex_core PUBLIC eats_script)
if(NOT EMSCRIPTEN)
    if(MSVC)
        target_compile_options(eats_proctex_core PRIVATE /openmp)
    else()
        target_compile_options(eats_proctex_core PRIVATE -fopenmp)
        target_link_libraries(eats_proctex_core PUBLIC -fopenmp)
    endif()
endif()

# 4. ThrowDice Core Library (Procedural 2D Renderer, Foley Audio, Multi-Touch, 3D Dice Physics & Rendering)
add_library(throwdice_core STATIC
    src/audio/audio_foley.cpp
    src/ui/batch_renderer_2d.cpp
    src/ui/svg_path.cpp
    src/ui/base64.cpp
    src/ui/monospace_font_8x16.cpp
    src/ui/theme.cpp
    src/ui/glyph/ebf_font.cpp
    src/ui/glyph/vector_font.cpp
    src/ui/glyph/glyph_packs.cpp
    src/render/card_canvas.cpp
    src/render/vector_binary.cpp
    src/render/procedural_background.cpp
    src/render/proctex_api.cpp
    src/input/multi_touch.cpp
    src/physics/dice_physics.cpp
    src/render/table_surface.cpp
    src/render/dice_renderer.cpp
    third_party/stb/stb_image.c
)
target_include_directories(throwdice_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw/deps
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nanosvg
)
if(NOT EMSCRIPTEN)
    target_include_directories(throwdice_core PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/wgpu/include
    )
    target_compile_definitions(throwdice_core PUBLIC EATS_ENABLE_WEBGPU)
elseif(THROWDICE_WEB_BACKEND STREQUAL "WebGL2")
    target_compile_definitions(throwdice_core PUBLIC EATS_ENABLE_WEBGL2)
else()
    target_compile_definitions(throwdice_core PUBLIC EATS_ENABLE_WEBGPU)
endif()
target_link_libraries(throwdice_core PUBLIC eats_script eats_proctex_core)

if(EMSCRIPTEN)
    add_executable(throwdice_web src/main.cpp)
    set_target_properties(throwdice_web PROPERTIES SUFFIX ".html")
    target_compile_definitions(throwdice_web PRIVATE NDEBUG)
    target_link_libraries(throwdice_web PRIVATE throwdice_core)

    set(THROWDICE_EM_LINK_FLAGS
        "-fwasm-exceptions"
        "-sUSE_GLFW=3"
        "-sALLOW_MEMORY_GROWTH=1"
        "-sINITIAL_MEMORY=67108864"
        "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','addRunDependency','removeRunDependency']"
        "--shell-file" "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
        "--preload-file" "${CMAKE_CURRENT_SOURCE_DIR}/themes@themes"
    )
    if(THROWDICE_WEB_BACKEND STREQUAL "WebGL2")
        list(APPEND THROWDICE_EM_LINK_FLAGS "-sFULL_ES3=1" "-sMAX_WEBGL_VERSION=2" "-sMIN_WEBGL_VERSION=2")
    else()
        target_compile_options(throwdice_core PUBLIC --use-port=emdawnwebgpu)
        target_compile_options(throwdice_web PRIVATE --use-port=emdawnwebgpu)
        list(APPEND THROWDICE_EM_LINK_FLAGS "--use-port=emdawnwebgpu")
    endif()
    target_link_options(throwdice_web PRIVATE ${THROWDICE_EM_LINK_FLAGS})
else()
    target_link_libraries(throwdice_core PUBLIC glfw)
    if(WIN32)
        set(WGPU_NATIVE_LIB "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wgpu/lib/wgpu_native.dll.lib")
        target_link_libraries(throwdice_core PUBLIC
            ole32 winmm user32 gdi32 shell32 "${WGPU_NATIVE_LIB}"
        )
    elseif(UNIX AND NOT APPLE)
        target_link_libraries(throwdice_core PUBLIC pthread dl m)
    endif()

    # 5. Main ThrowDice Native Executable
    add_executable(throwdice src/main.cpp)
    target_link_libraries(throwdice PRIVATE throwdice_core)

    if(WIN32)
        add_custom_command(TARGET throwdice POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wgpu/lib/wgpu_native.dll"
                "$<TARGET_FILE_DIR:throwdice>/wgpu_native.dll"
        )
    endif()
endif()
