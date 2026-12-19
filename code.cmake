wcmake_minimum_required(VERSION 3.16)
project(RobRunESP LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(esp WIN32 external_esp.cpp)
target_link_libraries(esp user32 gdi32)

if(MSVC)
    target_compile_options(esp PRIVATE /EHsc /O2 /W3)
endif()