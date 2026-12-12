cmake_minimum_required(VERSION 3.12) # cxx_std_20
project(DEM-Tools)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# CMake 4.x removed compatibility with cmake_minimum_required(VERSION < 3.5), which some third-party deps still declare
# (meshoptimizer, pugixml). This raises their policy version without modifying their code. Older CMake ignores it.
# The environment variable covers nested CMake runs, like the RapidJSON download in GLTFSDK.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
set(ENV{CMAKE_POLICY_VERSION_MINIMUM} 3.5)

if (CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(DEM_TOOLS_ARCH_SUFFIX x86)
else()
    set(DEM_TOOLS_ARCH_SUFFIX x64)
endif()

# We don't disable exceptions & RTTI in tools, because they aren't runtime.
# If required, sample setup can be found in engine dependencies CMakeLists.txt.

include(../CMake/DEMCMakeUtils.cmake)

if(MSVC)
	add_compile_options(/MP)
endif()

#???run python script to update cmake src lists?

add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/Common" "${CMAKE_CURRENT_BINARY_DIR}/Common")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/SceneCommon" "${CMAKE_CURRENT_BINARY_DIR}/SceneCommon")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/ShaderCompiler" "${CMAKE_CURRENT_BINARY_DIR}/ShaderCompiler")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/ContentForge" "${CMAKE_CURRENT_BINARY_DIR}/ContentForge")

# HACK: empty generator expressions are used for config suffix suppression
set(DEM_TOOLS_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/$<$<BOOL:FALSE>:>")
set(DEM_TOOLS_BIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin/$<$<BOOL:FALSE>:>")

get_all_targets(DEM_TOOLS_TARGETS "${CMAKE_CURRENT_SOURCE_DIR}")
foreach(_TARGET_NAME IN LISTS DEM_TOOLS_TARGETS)

	set_target_properties(${_TARGET_NAME} PROPERTIES
		ARCHIVE_OUTPUT_DIRECTORY ${DEM_TOOLS_LIB_DIR}
		LIBRARY_OUTPUT_DIRECTORY ${DEM_TOOLS_LIB_DIR}
		RUNTIME_OUTPUT_DIRECTORY ${DEM_TOOLS_BIN_DIR}
		DEBUG_POSTFIX "_d"
	)

	foreach(_CONFIG IN LISTS CMAKE_CONFIGURATION_TYPES)
		string(TOUPPER "${_CONFIG}" _CONFIG)
		set_target_properties(${_TARGET_NAME} PROPERTIES
			ARCHIVE_OUTPUT_DIRECTORY_${_CONFIG} ${DEM_TOOLS_LIB_DIR}
			LIBRARY_OUTPUT_DIRECTORY_${_CONFIG} ${DEM_TOOLS_LIB_DIR}
			RUNTIME_OUTPUT_DIRECTORY_${_CONFIG} ${DEM_TOOLS_BIN_DIR}
		)
	endforeach()

endforeach()
