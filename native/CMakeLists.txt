cmake_minimum_required(VERSION 3.25)
project(LumenNative LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT keeps the executable self-contained like Pulse's release build.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# The resource script needs absolute paths for the icon and manifest.
set(LUMEN_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/lumen.ico")
set(LUMEN_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/src/lumen.manifest")
configure_file(src/lumen.rc.in "${CMAKE_CURRENT_BINARY_DIR}/lumen.rc" @ONLY)

add_executable(lumen WIN32
    src/main.cpp
    src/app.cpp
    src/render.cpp
    src/ui.cpp
    src/data.cpp
    src/data_crud.cpp
    src/util.cpp
    src/theme.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/lumen.rc"
)

set_target_properties(lumen PROPERTIES OUTPUT_NAME "Lumen")

target_include_directories(lumen PRIVATE src)
target_compile_definitions(lumen PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(lumen PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus /Zi)
# The manifest is embedded through the resource script, so the linker must not
# generate a second copy of it.
target_link_options(lumen PRIVATE /DEBUG /MANIFEST:NO)

target_link_libraries(lumen PRIVATE
    d2d1 dwrite d3d11 dxgi dwmapi uxtheme imm32
    comctl32 shell32 advapi32 ole32 uuid shlwapi user32 gdi32
)
