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
FetchContent_Declare(nlohmann_json
    URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
    URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187
    SOURCE_SUBDIR single_include
)
FetchContent_MakeAvailable(nlohmann_json)
add_library(json_headers INTERFACE)
target_include_directories(json_headers SYSTEM INTERFACE ${nlohmann_json_SOURCE_DIR}/single_include)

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

add_library(telemetry STATIC
    src/app/sampler.cpp
    src/collectors/battery.cpp
    src/collectors/diagnostics.cpp
    src/collectors/sensors.cpp
    src/collectors/storage.cpp
    src/collectors/system.cpp
    src/helper/client.cpp
    src/report/export.cpp
)
target_compile_features(telemetry PUBLIC cxx_std_20)
target_compile_options(telemetry PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(telemetry PUBLIC src)
target_link_libraries(telemetry PUBLIC Threads::Threads PRIVATE json_headers)

add_library(console_ui STATIC
    src/ui/console.cpp src/ui/dashboard.cpp src/ui/stress.cpp src/ui/hardware.cpp
)
target_compile_options(console_ui PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(console_ui PUBLIC imgui_sdl telemetry)

add_executable(siliconoscopy src/app/main.cpp)
target_compile_options(siliconoscopy PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(siliconoscopy PRIVATE console_ui)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(silicon-helper src/helper/server.cpp src/helper/stress.cpp src/helper/hardware.cpp src/helper/volume.cpp)
    target_compile_features(silicon-helper PRIVATE cxx_std_20)
    target_include_directories(silicon-helper PRIVATE src)
    target_compile_options(silicon-helper PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(test_console tests/console.cpp)
    target_link_libraries(test_console PRIVATE console_ui)
    add_test(NAME dashboard COMMAND test_console "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/laptop")
    set_tests_properties(dashboard PROPERTIES TIMEOUT 20)

    add_executable(test_verification tests/verification.cpp)
    target_link_libraries(test_verification PRIVATE console_ui)
    add_test(NAME verification COMMAND test_verification "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/laptop")
    set_tests_properties(verification PROPERTIES TIMEOUT 60)

    add_executable(test_sampler tests/sampler.cpp)
    target_link_libraries(test_sampler PRIVATE telemetry)
    add_test(NAME sampler COMMAND test_sampler)
    set_tests_properties(sampler PROPERTIES TIMEOUT 20)
    add_executable(test_diagnostics tests/diagnostics.cpp)
    target_link_libraries(test_diagnostics PRIVATE telemetry json_headers)
    foreach(scenario IN ITEMS laptop desktop missing-sensor failing-disk battery smart report protocol)
        add_test(NAME diagnostics.${scenario}
                 COMMAND test_diagnostics ${scenario} "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    endforeach()
endif()

# Use the same relative assets in the build directory and installed bundle.
set(console_fonts assets/fonts/IBMPlexMono-Medium.ttf assets/fonts/IBMPlexMono-OFL.txt)
file(COPY ${console_fonts} DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/fonts")
configure_file("${imgui_SOURCE_DIR}/LICENSE.txt" imgui-LICENSE.txt COPYONLY)
configure_file("${nlohmann_json_SOURCE_DIR}/LICENSE.MIT" json-LICENSE.txt COPYONLY)
install(TARGETS siliconoscopy RUNTIME DESTINATION bin)
install(FILES ${console_fonts} DESTINATION bin/fonts)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/imgui-LICENSE.txt"
              "${CMAKE_CURRENT_BINARY_DIR}/json-LICENSE.txt" DESTINATION bin)
