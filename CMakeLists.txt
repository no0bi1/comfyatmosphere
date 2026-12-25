# 32-bit only: the 1.12 client is x86, so the DLL loaded into it must be too.
#   cmake -B build -A Win32 && cmake --build build --config Release
cmake_minimum_required(VERSION 3.15)
# CMP0091 must be NEW before project() for CMAKE_MSVC_RUNTIME_LIBRARY to take effect.
cmake_policy(SET CMP0091 NEW)

# Static CRT: the DLL is dropped into a game folder that may have no VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(comfyatmos CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(comfyatmos SHARED
    src/comfyatmos.cpp
    src/config.cpp
    src/client.cpp
    src/depth.cpp
    src/shadow.cpp
    src/sunshadows.cpp
    src/bodymask.cpp
    src/models.cpp
    src/mpq.cpp
    src/sun.cpp
    src/sunpath.cpp
)

# comfyatmos.dll, loaded by VanillaFixes from dlls.txt. It exports nothing. The DLL lands in the project root
# next to comfyatmos.ini; the empty $<0:> stops MSVC adding a per-config subfolder.
set_target_properties(comfyatmos PROPERTIES
    OUTPUT_NAME "comfyatmos"
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}$<0:>")

if(MSVC)
    target_compile_options(comfyatmos PRIVATE /W3 /permissive- /GS-)
endif()
