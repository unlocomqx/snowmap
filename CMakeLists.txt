cmake_minimum_required(VERSION 3.20)
project(snowmap C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(STATIC_RUNTIME -static -static-libgcc -static-libstdc++ -s)

set(MH third_party/minhook/src)
add_library(minhook STATIC ${MH}/buffer.c ${MH}/hook.c ${MH}/trampoline.c ${MH}/hde/hde32.c ${MH}/hde/hde64.c)
target_include_directories(minhook PUBLIC third_party/minhook/include)

set(IMGUI third_party/imgui)
add_library(imgui STATIC
  ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
  ${IMGUI}/backends/imgui_impl_dx11.cpp ${IMGUI}/backends/imgui_impl_win32.cpp)
target_include_directories(imgui PUBLIC ${IMGUI} ${IMGUI}/backends)
target_link_libraries(imgui PUBLIC d3d11 d3dcompiler dxgi dwmapi gdi32)

add_library(snowmap SHARED
  src/main.cpp src/log.cpp src/config.cpp src/memory.cpp src/scanner.cpp src/tracker.cpp
  src/textures.cpp src/input.cpp src/overlay.cpp src/minimap.cpp src/debug_ui.cpp)
target_include_directories(snowmap PRIVATE src third_party/json)
target_link_libraries(snowmap PRIVATE imgui minhook d3d11 dxgi)
target_compile_options(snowmap PRIVATE -Wall -Wextra)
target_link_options(snowmap PRIVATE ${STATIC_RUNTIME})
set_target_properties(snowmap PROPERTIES PREFIX "" OUTPUT_NAME SnowMap SUFFIX ".asi")

add_library(dinput8 SHARED src/proxy/dinput8.cpp src/proxy/dinput8.def)
target_link_options(dinput8 PRIVATE ${STATIC_RUNTIME})
set_target_properties(dinput8 PROPERTIES PREFIX "")
