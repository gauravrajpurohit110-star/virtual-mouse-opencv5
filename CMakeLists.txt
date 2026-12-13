cmake_minimum_required(VERSION 3.20)
project(virtual_mouse VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(OpenCV 5 REQUIRED)
find_package(Threads REQUIRED)

add_executable(virtual_mouse
    src/main.cpp
    src/hand_tracker.cpp
    src/mouse_controller.cpp
)

target_include_directories(virtual_mouse PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${OpenCV_INCLUDE_DIRS}
)

target_link_libraries(virtual_mouse PRIVATE
    ${OpenCV_LIBS}
    Threads::Threads
)

if(WIN32)
    target_link_libraries(virtual_mouse PRIVATE user32)
endif()

if(MSVC)
    target_compile_options(virtual_mouse PRIVATE /O2 /arch:AVX2 /W4 /EHsc)
    target_compile_definitions(virtual_mouse PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(virtual_mouse PRIVATE -O3 -mavx2 -mfma -Wall -Wextra)
endif()
