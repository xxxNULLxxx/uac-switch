cmake_minimum_required(VERSION 3.24)
project(UACSwitch VERSION 1.0.0 LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "Use the x64 MSVC toolchain on Windows. For Visual Studio, pass -A x64.")
endif()

enable_language(RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
                        WINVER=0x0A00 _WIN32_WINNT=0x0A00)
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/W4;/utf-8;/permissive-;/Zc:__cplusplus;/sdl;/guard:cf>"
                    "$<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:/O1;/Gy;/Gw>")
add_link_options(/DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /GUARD:CF /CETCOMPAT
                 "$<$<CONFIG:Release>:/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>")

# The GUI resources embed the application manifest and all icons. Keep the
# resource search path independent of the generator's working directory.
function(use_app_resources target)
    target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/src/app.rc")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_options(${target} PRIVATE /MANIFEST:NO)
endfunction()

set(ui_sources "${PROJECT_SOURCE_DIR}/src/paint.cpp" "${PROJECT_SOURCE_DIR}/src/placement.cpp")
set(ui_libraries user32 shell32 gdi32 advapi32 dwmapi comctl32 ole32 shcore uuid propsys)

add_executable(uac_switch WIN32 src/main.cpp src/policy.cpp ${ui_sources})
set_target_properties(uac_switch PROPERTIES OUTPUT_NAME "UAC Switch")
use_app_resources(uac_switch)
target_link_libraries(uac_switch PRIVATE ${ui_libraries})

add_executable(uninstaller WIN32 src/uninstall.cpp)
set_target_properties(uninstaller PROPERTIES OUTPUT_NAME "Uninstall UAC Switch")
use_app_resources(uninstaller)
target_compile_definitions(uninstaller PRIVATE REMOVE_BUILD)
target_link_libraries(uninstaller PRIVATE advapi32 comctl32 ole32 shell32 user32 uuid)

# This console program looks for both payloads next to its own executable.
# Building it does not install anything or touch Windows settings.
add_executable(installer src/install.cpp)
set_target_properties(installer PROPERTIES OUTPUT_NAME "Install UAC Switch")
use_app_resources(installer)
target_compile_definitions(installer PRIVATE INSTALL_BUILD)
target_link_libraries(installer PRIVATE advapi32 ktmw32 ole32 propsys shell32 uuid version)
add_dependencies(installer uac_switch uninstaller)

option(BUILD_TESTING "Build isolated regression tests" OFF)
if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
endif()
