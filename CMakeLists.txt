cmake_minimum_required(VERSION 3.20)
project(Siliconoscopy LANGUAGES CXX)

find_package(SDL2 2.0.18 REQUIRED CONFIG)
find_package(Threads REQUIRED)
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(imgui
    URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.91.9b
    URL_HASH SHA256=8e1bbc76c71d74fef2fb85db7e7ca8eba13d6a86623c54992b60162db554ffdb
)
FetchContent_MakeAvailable(imgui)
add_library(imgui_sdl STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp
)
target_include_directories(imgui_sdl PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui_sdl PUBLIC SDL2::SDL2)

add_library(telemetry STATIC src/collectors/temperature.cpp)
target_compile_features(telemetry PUBLIC cxx_std_20)
target_compile_options(telemetry PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(telemetry PUBLIC src)
target_link_libraries(telemetry PUBLIC Threads::Threads)

add_executable(siliconoscopy src/app/main.cpp src/ui/dashboard.cpp)
target_compile_options(siliconoscopy PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(siliconoscopy PRIVATE imgui_sdl telemetry)

include(CTest)
if(BUILD_TESTING)
    add_executable(test_temperature tests/temperature.cpp)
    target_link_libraries(test_temperature PRIVATE telemetry)
    add_test(NAME temperature COMMAND test_temperature)
    set_tests_properties(temperature PROPERTIES TIMEOUT 20)
endif()

# Use the same relative assets in the build directory and installed bundle.
file(COPY assets/fonts DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
configure_file("${imgui_SOURCE_DIR}/LICENSE.txt" imgui-LICENSE.txt COPYONLY)
install(TARGETS siliconoscopy RUNTIME DESTINATION bin)
install(DIRECTORY assets/fonts DESTINATION bin)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/imgui-LICENSE.txt" DESTINATION bin)
