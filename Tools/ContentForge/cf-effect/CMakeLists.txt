cmake_minimum_required(VERSION 3.12) # cxx_std_20
project(cf-effect)

include("${CMAKE_CURRENT_SOURCE_DIR}/src.cmake")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${DEM_CF_EFFECT_HEADERS} ${DEM_CF_EFFECT_SOURCES})
add_executable(cf-effect ${DEM_CF_EFFECT_HEADERS} ${DEM_CF_EFFECT_SOURCES})
target_include_directories(cf-effect PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cf-effect PRIVATE ToolsCommon)
