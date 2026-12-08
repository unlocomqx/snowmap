cmake_minimum_required(VERSION 3.20)
if(CMAKE_HOST_APPLE AND NOT CMAKE_TOOLCHAIN_FILE)
  project(snowmap C CXX OBJCXX)
else()
  project(snowmap C CXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_STANDARD 20)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(IMGUI third_party/imgui)
set(IMGUI_CORE ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp)
set(COMMON src/config.cpp src/log.cpp src/hotkeys.cpp src/minimap.cpp src/debug_ui.cpp)

if(WIN32)
  set(STATIC_RUNTIME -static -static-libgcc -static-libstdc++ -s)

  set(MH third_party/minhook/src)
  add_library(minhook STATIC ${MH}/buffer.c ${MH}/hook.c ${MH}/trampoline.c ${MH}/hde/hde32.c ${MH}/hde/hde64.c)
  target_include_directories(minhook PUBLIC third_party/minhook/include)

  add_library(imgui STATIC ${IMGUI_CORE} ${IMGUI}/backends/imgui_impl_dx11.cpp ${IMGUI}/backends/imgui_impl_win32.cpp)
  target_include_directories(imgui PUBLIC ${IMGUI} ${IMGUI}/backends)
  target_link_libraries(imgui PUBLIC d3d11 d3dcompiler dxgi dwmapi gdi32)

  add_library(snowmap SHARED ${COMMON}
    src/win/main.cpp src/win/memory.cpp src/win/scanner.cpp src/win/tracker.cpp
    src/win/textures.cpp src/win/input.cpp src/win/overlay.cpp)
  target_include_directories(snowmap PRIVATE src src/win third_party/json)
  target_link_libraries(snowmap PRIVATE imgui minhook d3d11 dxgi)
  target_compile_options(snowmap PRIVATE -Wall -Wextra)
  target_link_options(snowmap PRIVATE ${STATIC_RUNTIME})
  set_target_properties(snowmap PROPERTIES PREFIX "" OUTPUT_NAME SnowMap SUFFIX ".asi")

  add_library(dinput8 SHARED src/win/proxy/dinput8.cpp src/win/proxy/dinput8.def)
  target_link_options(dinput8 PRIVATE ${STATIC_RUNTIME})
  set_target_properties(dinput8 PROPERTIES PREFIX "")
elseif(APPLE)
  add_library(imgui STATIC ${IMGUI_CORE} ${IMGUI}/backends/imgui_impl_metal.mm)
  target_include_directories(imgui PUBLIC ${IMGUI} ${IMGUI}/backends)
  target_compile_options(imgui PRIVATE -fobjc-arc -fvisibility=hidden)
  set_target_properties(imgui PROPERTIES POSITION_INDEPENDENT_CODE ON)

  set(MAC_FLAGS -Wall -Wextra -fvisibility=hidden $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)

  add_library(snowmap_core SHARED ${COMMON}
    src/mac/core.mm src/mac/tracker.cpp src/mac/terrain.mm src/mac/levelmap.mm src/mac/gamewaypoints.cpp src/mac/pois.cpp src/mac/textures.mm src/mac/input.mm src/mac/overlay.mm)
  target_include_directories(snowmap_core PRIVATE src src/mac third_party/json)
  target_compile_options(snowmap_core PRIVATE ${MAC_FLAGS})
  target_link_libraries(snowmap_core PRIVATE imgui "-framework Foundation" "-framework AppKit" "-framework Metal"
    "-framework QuartzCore" "-framework GameController" "-framework ImageIO" "-framework CoreGraphics")
  target_link_options(snowmap_core PRIVATE -Wl,-install_name,@rpath/snowmap_core.dylib -Wl,-exported_symbol,_snowmap_core_init
    -Wl,-dead_strip -Wl,-x)
  set_target_properties(snowmap_core PROPERTIES PREFIX "" SUFFIX ".dylib")

  add_library(snowmap SHARED src/log.cpp src/mac/loader.mm)
  target_include_directories(snowmap PRIVATE src src/mac)
  target_compile_options(snowmap PRIVATE ${MAC_FLAGS})
  target_link_libraries(snowmap PRIVATE "-framework Foundation" "-framework AppKit" "-framework Metal" "-framework QuartzCore")
  target_link_options(snowmap PRIVATE -Wl,-install_name,@rpath/lib_MR2_SpinTires.dylib -Wl,-rpath,@loader_path -Wl,-exported_symbol,_main
    -Wl,-dead_strip -Wl,-x)
  set_target_properties(snowmap PROPERTIES PREFIX "" OUTPUT_NAME lib_MR2_SpinTires SUFFIX ".dylib")
  add_dependencies(snowmap snowmap_core)
endif()
