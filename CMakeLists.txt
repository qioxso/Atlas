cmake_minimum_required(VERSION 3.24)
project(RootAtlas VERSION 1.0 LANGUAGES CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8> $<$<COMPILE_LANGUAGE:CXX>:/W4> $<$<COMPILE_LANGUAGE:CXX>:/permissive->)
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)

add_library(roots STATIC src/solver.cpp src/engine.cpp)
target_include_directories(roots PUBLIC src)

# Embed the compiled shaders: no files to locate or compile at startup.
find_program(FXC fxc HINTS "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64" REQUIRED)
function(shader entry profile)
  add_custom_command(OUTPUT "${entry}.h"
    COMMAND "${FXC}" /nologo /O3 /T ${profile} /E ${entry} /Fh "${entry}.h" /Vn ${entry} "${CMAKE_CURRENT_SOURCE_DIR}/src/density.hlsl"
    DEPENDS src/density.hlsl VERBATIM)
endfunction()
shader(screenVS vs_5_0)
shader(densityPS ps_5_0)
add_executable(RootAtlas WIN32 src/main.cpp src/graphics.cpp src/interface.cpp screenVS.h densityPS.h assets/app.rc)
target_include_directories(RootAtlas PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" assets)
target_link_libraries(RootAtlas PRIVATE roots d3d11 dxgi d2d1 dwrite windowscodecs ole32 comdlg32 dwmapi)
set_target_properties(RootAtlas PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/output")

enable_testing()
add_executable(root_tests tests/root_tests.cpp)
target_link_libraries(root_tests PRIVATE roots)
add_test(NAME mathematics_and_workers COMMAND root_tests)
add_test(NAME histogram_equivalence COMMAND root_tests --histogram)
add_test(NAME exact_enumeration COMMAND root_tests --exact)
add_test(NAME maximum_sampling COMMAND root_tests --stress)
add_test(NAME render_and_export COMMAND RootAtlas --test-render "${CMAKE_CURRENT_BINARY_DIR}")
set_tests_properties(render_and_export PROPERTIES TIMEOUT 90)
