cmake_minimum_required(VERSION 3.12) # cxx_std_20
project(DEM-Tools-Common)

include(src.cmake)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${DEM_TOOLS_COMMON_HEADERS} ${DEM_TOOLS_COMMON_SOURCES})

# Not in src.cmake because it is generated from this folder
set(DEM_LOW_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../DEM/Low/src")
set(DEM_TOOLS_ENGINE_SOURCES
	"${DEM_LOW_DIR}/Data/HRD/HRDErrors.cpp"
	"${DEM_LOW_DIR}/Data/HRD/HRDFirstPassAVX2.cpp"
	"${DEM_LOW_DIR}/Data/HRD/HRDIndex.cpp"
	"${DEM_LOW_DIR}/Data/HRD/HRDNumbers.cpp"
	"${DEM_LOW_DIR}/Data/HRD/HRDWriter.cpp"
	"${DEM_LOW_DIR}/System/CPU.cpp"
)

add_library(ToolsCommon STATIC ${DEM_TOOLS_COMMON_HEADERS} ${DEM_TOOLS_COMMON_SOURCES} ${DEM_TOOLS_ENGINE_SOURCES})
target_include_directories(ToolsCommon PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../Deps/CLI11")
target_include_directories(ToolsCommon PRIVATE "${DEM_LOW_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../Deps/fmt/include" "${CMAKE_CURRENT_SOURCE_DIR}/../../Deps/tracy/public")
target_compile_definitions(ToolsCommon PRIVATE FMT_HEADER_ONLY=1 $<$<BOOL:${WIN32}>:DEM_PLATFORM_WIN32=1>)
target_compile_features(ToolsCommon PUBLIC cxx_std_20)
if(MSVC)
	target_compile_options(ToolsCommon PRIVATE /utf-8)
	set_source_files_properties("${DEM_LOW_DIR}/Data/HRD/HRDFirstPassAVX2.cpp" PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
endif()
