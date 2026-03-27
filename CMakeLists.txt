cmake_minimum_required(VERSION 3.16)
project(amdsmi_sim_test LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

add_executable(amdsmi_sim_test
    main.cpp
    amdsmi_sim.cpp
    net_sim_engine.cpp
)

target_include_directories(amdsmi_sim_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(amdsmi_sim_test PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(amdsmi_sim_test PRIVATE Threads::Threads)
