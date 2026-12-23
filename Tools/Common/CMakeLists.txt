cmake_minimum_required(VERSION 3.12) # cxx_std_20
project(DEM-Tools-Common)

include(src.cmake)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${DEM_TOOLS_COMMON_HEADERS} ${DEM_TOOLS_COMMON_SOURCES})
add_library(ToolsCommon STATIC ${DEM_TOOLS_COMMON_HEADERS} ${DEM_TOOLS_COMMON_SOURCES})
target_include_directories(ToolsCommon PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../Deps/CLI11")
target_include_directories(ToolsCommon PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../DEM/Low/src")
target_compile_features(ToolsCommon PUBLIC cxx_std_20)
