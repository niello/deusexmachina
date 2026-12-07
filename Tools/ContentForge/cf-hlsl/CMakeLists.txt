cmake_minimum_required(VERSION 3.12) # cxx_std_20
project(cf-hlsl)

include("${CMAKE_CURRENT_SOURCE_DIR}/src.cmake")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${DEM_CF_HLSL_HEADERS} ${DEM_CF_HLSL_SOURCES})
add_executable(cf-hlsl ${DEM_CF_HLSL_HEADERS} ${DEM_CF_HLSL_SOURCES})
target_include_directories(cf-hlsl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cf-hlsl PRIVATE ToolsCommon ShaderCompiler)
