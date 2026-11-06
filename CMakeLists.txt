cmake_minimum_required(VERSION 3.20)
project(CampusRoute VERSION 0.1.0 LANGUAGES CXX)

add_library(campusroute_core src/project_info.cpp)
target_include_directories(campusroute_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(campusroute_core PUBLIC cxx_std_20)
set_target_properties(campusroute_core PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(campusroute_core PRIVATE /W4)
else()
    target_compile_options(campusroute_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(campusroute apps/cli/main.cpp)
target_link_libraries(campusroute PRIVATE campusroute_core)
set_target_properties(campusroute PROPERTIES CXX_EXTENSIONS OFF)
