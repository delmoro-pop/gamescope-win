cmake_minimum_required(VERSION 3.24)
project(winscope LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
  message(FATAL_ERROR "Este target é exclusivo para Windows 10/11 (x64).")
endif()

add_executable(winscope WIN32
  src/main.cpp
  src/win32_compositor.cpp
  src/capture_wgc.cpp
  src/frame_pacer.cpp
)

target_compile_definitions(winscope PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  WINSCOPE_USE_WGC=1
  WINSCOPE_LOWEND_SDR=1
  WINSCOPE_USE_FP16_MATH=1
  WINSCOPE_SHADER_MODE_CAS_LITE=1
)

# Otimizações leves e binário compacto para hardware de entrada (/utf-8 corrige acentos no MSVC)
if(MSVC)
  target_compile_options(winscope PRIVATE
    /utf-8 /O2 /Oi /Ot /GL /arch:SSE2 /W4 /EHsc
    $<$<CONFIG:Release>:/MT>
  )
  target_link_options(winscope PRIVATE /LTCG /SUBSYSTEM:WINDOWS)
else()
  target_compile_options(winscope PRIVATE
    -O2 -fno-exceptions -Wall -Wextra -msse4.1
  )
endif()

target_link_libraries(winscope PRIVATE
  d3d11 dxgi d3dcompiler
  dwmapi
  avrt
  winmm
  shell32
  user32
  gdi32
  windowsapp
)

# Copia o shader HLSL junto do executável
add_custom_command(TARGET winscope POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_SOURCE_DIR}/shaders/upscale.hlsl"
    "$<TARGET_FILE_DIR:winscope>/upscale.hlsl"
)

# Launcher nativo estilo Magpie / Lossless Scaling com suporte a Gamepad (XInput)
add_executable(winscope-launcher WIN32
  src/launcher_main.cpp
)

target_compile_definitions(winscope-launcher PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
)

if(MSVC)
  target_compile_options(winscope-launcher PRIVATE
    /utf-8 /O2 /Oi /Ot /GL /arch:SSE2 /W4 /EHsc
    $<$<CONFIG:Release>:/MT>
  )
  target_link_options(winscope-launcher PRIVATE /LTCG /SUBSYSTEM:WINDOWS)
else()
  target_compile_options(winscope-launcher PRIVATE
    -O2 -fno-exceptions -Wall -Wextra -msse4.1
  )
endif()

target_link_libraries(winscope-launcher PRIVATE
  xinput
  comdlg32
  shell32
  user32
  gdi32
  dwmapi
  winmm
)

# Repositório base do fork: https://github.com/delmoro-pop/gamescope-win.git
cmake_minimum_required(VERSION 3.24)
project(winscope LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
  message(FATAL_ERROR "Este target é exclusivo para Windows 10/11 (x64).")
endif()

add_executable(winscope WIN32
  src/main.cpp
  src/win32_compositor.cpp
  src/capture_wgc.cpp
  src/frame_pacer.cpp
)

target_compile_definitions(winscope PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  WINSCOPE_USE_WGC=1
  WINSCOPE_LOWEND_SDR=1
  WINSCOPE_USE_FP16_MATH=1
  WINSCOPE_SHADER_MODE_CAS_LITE=1
)

# Otimizações leves e binário compacto para hardware de entrada (/utf-8 corrige acentos no MSVC)
if(MSVC)
  target_compile_options(winscope PRIVATE
    /utf-8 /O2 /Oi /Ot /GL /arch:SSE2 /W4 /EHsc
    $<$<CONFIG:Release>:/MT>
  )
  target_link_options(winscope PRIVATE /LTCG /SUBSYSTEM:WINDOWS)
else()
  target_compile_options(winscope PRIVATE
    -O2 -fno-exceptions -Wall -Wextra -msse4.1
  )
endif()

target_link_libraries(winscope PRIVATE
  d3d11 dxgi d3dcompiler
  dwmapi
  avrt
  winmm
  shell32
  user32
  gdi32
  windowsapp
)

# Copia o shader HLSL junto do executável
add_custom_command(TARGET winscope POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_SOURCE_DIR}/shaders/upscale.hlsl"
    "$<TARGET_FILE_DIR:winscope>/upscale.hlsl"
)

# Launcher nativo estilo Magpie / Lossless Scaling com suporte a Gamepad (XInput)
add_executable(winscope-launcher WIN32
  src/launcher_main.cpp
)

target_compile_definitions(winscope-launcher PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
)

if(MSVC)
  target_compile_options(winscope-launcher PRIVATE
    /utf-8 /O2 /Oi /Ot /GL /arch:SSE2 /W4 /EHsc
    $<$<CONFIG:Release>:/MT>
  )
  target_link_options(winscope-launcher PRIVATE /LTCG /SUBSYSTEM:WINDOWS)
else()
  target_compile_options(winscope-launcher PRIVATE
    -O2 -fno-exceptions -Wall -Wextra -msse4.1
  )
endif()

target_link_libraries(winscope-launcher PRIVATE
  xinput
  comdlg32
  shell32
  user32
  gdi32
  dwmapi
  winmm
)

# Repositório base do fork: https://github.com/delmoro-pop/gamescope-win.git
cmake_minimum_required(VERSION 3.24)
project(winscope LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
  message(FATAL_ERROR "Este target é exclusivo para Windows 10/11 (x64).")
endif()

add_executable(winscope WIN32
  src/main.cpp
  src/win32_compositor.cpp
  src/capture_wgc.cpp
  src/frame_pacer.cpp
)

target_compile_definitions(winscope PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  WINSCOPE_USE_WGC=1
  WINSCOPE_LOWEND_SDR=1
  WINSCOPE_USE_FP16_MATH=1
  WINSCOPE_SHADER_MODE_CAS_LITE=1
)

# Otimizações leves e binário compacto para hardware de entrada (/utf-8 corrige acentos no MSVC)
if(MSVC)
  target_compile_options(winscope PRIVATE
    /utf-8 /O2 /Oi /Ot /GL /arch:SSE2 /W4 /EHsc
    $<$<CONFIG:Release>:/MT>
  )
  target_link_options(winscope PRIVATE /LTCG /SUBSYSTEM:WINDOWS)
else()
  target_compile_options(winscope PRIVATE
    -O2 -fno-exceptions -Wall -Wextra -msse4.1
  )
endif()

target_link_libraries(winscope PRIVATE
  d3d11 dxgi d3dcompiler
  dwmapi
  avrt
  winmm
  shell32
  user32
  gdi32
  windowsapp
)

# Copia o shader HLSL junto do executável
add_custom_command(TARGET winscope POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_SOURCE_DIR}/shaders/upscale.hlsl"
    "$<TARGET_FILE_DIR:winscope>/upscale.hlsl"
)

# Launcher nativo estilo Magpie / Lossless Scaling com suporte a Gamepad (XInput)
add_executable(winscope-launcher WIN32
  src/launcher_main.cpp
)

target_compile_definitions(winscope-launcher PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
)

if(MSVC)
  target_compile_options(winscope-launcher PRIVATE
    /utf-8 /O2 /Oi /Ot /GL /arch:SSE2 /W4 /EHsc
    $<$<CONFIG:Release>:/MT>
  )
  target_link_options(winscope-launcher PRIVATE /LTCG /SUBSYSTEM:WINDOWS)
else()
  target_compile_options(winscope-launcher PRIVATE
    -O2 -fno-exceptions -Wall -Wextra -msse4.1
  )
endif()

target_link_libraries(winscope-launcher PRIVATE
  xinput
  comdlg32
  shell32
  user32
  gdi32
  dwmapi
  winmm
)

# Repositório base do fork: https://github.com/delmoro-pop/gamescope-win.git
