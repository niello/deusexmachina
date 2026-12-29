cmake_minimum_required(VERSION 3.12) # cxx_std_20
#cmake_policy(SET CMP0048 NEW)
project(deusexmachina) # VERSION 0.1.0)

# TODO: make project version work without breaking deps (CMP0048)
# TODO: exclude platform-specific sources & headers from unsupported platforms,?hide DEM_PLATFORM_WIN32 etc to PRIVATE?
# TODO: conditional addition of Win32, D3D9, D3D11 sources, headers & libs

include(CheckIncludeFile)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT "DEMRPG")

option(DEM_RENDER_DEBUG "Debug rendering API" ON)
option(DEM_DISABLE_CXX_EXCEPTIONS "Disable C++ exceptions" ON)
option(DEM_DISABLE_CXX_RTTI "Disable C++ RTTI" ON)
option(DEM_ASAN "Enable address sanitizer" OFF)
set(DEM_CPU_ARCH "SSE2" CACHE STRING "Instruction set the build requires from a CPU. SSE2 runs on any x64 CPU, AVX needs one from 2011 or newer, AVX2 from 2013 or newer.")
set_property(CACHE DEM_CPU_ARCH PROPERTY STRINGS SSE2 AVX AVX2)
option(DEM_CPU_PCLMULQDQ "Use PCLMULQDQ on CPUs without AVX2. HRD loads slightly faster on most of them, but slower on those with SSSE3 and without this instruction, mostly from before 2011." ON)
set(DEM_PREBUILT_DEPS_PATH "${CMAKE_CURRENT_SOURCE_DIR}/Deps/Build" CACHE STRING "Prebuilt dependency package location")
if(EXISTS ${DEM_PREBUILT_DEPS_PATH})
	option(DEM_PREBUILT_DEPS "Use prebuilt dependencies" ON)
else()
	option(DEM_PREBUILT_DEPS "Use prebuilt dependencies" OFF)
endif()

message(STATUS "DEM_RENDER_DEBUG = ${DEM_RENDER_DEBUG}")
message(STATUS "DEM_ASAN = ${DEM_ASAN}")
message(STATUS "DEM_CPU_ARCH = ${DEM_CPU_ARCH}")
message(STATUS "DEM_CPU_PCLMULQDQ = ${DEM_CPU_PCLMULQDQ}")

include(CMake/DEMCMakeUtils.cmake)

if(MSVC)
	# Set for the directory, so it applies to all targets defined below, including dependencies
	add_compile_options(/bigobj /MP)
endif()

# CPU instruction set. Applied to everything built here including dependencies, and passed to engine users
# through DEMLow, so that inline code from engine headers is compiled the same way everywhere.
get_property(_CPU_ARCHS CACHE DEM_CPU_ARCH PROPERTY STRINGS)
if(NOT DEM_CPU_ARCH IN_LIST _CPU_ARCHS)
	message(FATAL_ERROR "DEM_CPU_ARCH must be one of ${_CPU_ARCHS}, got '${DEM_CPU_ARCH}'")
endif()
if(MSVC)
	if(NOT DEM_CPU_ARCH STREQUAL "SSE2") # SSE2 is the MSVC default for both x86 and x64
		set(DEM_CPU_ARCH_FLAGS "/arch:${DEM_CPU_ARCH}")
	endif()
elseif(DEM_CPU_ARCH STREQUAL "AVX")
	set(DEM_CPU_ARCH_FLAGS -mavx)
elseif(DEM_CPU_ARCH STREQUAL "AVX2")
	set(DEM_CPU_ARCH_FLAGS -mavx2 -mfma -mf16c -mbmi -mbmi2 -mlzcnt) # The set MSVC /arch:AVX2 allows
endif()
if(DEM_CPU_PCLMULQDQ AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC") # MSVC doesn't need a flag for it
	list(APPEND DEM_CPU_ARCH_FLAGS -mpclmul)
endif()
add_compile_options(${DEM_CPU_ARCH_FLAGS})

if(MSVC AND DEM_DISABLE_CXX_EXCEPTIONS)
	if(CMAKE_CXX_FLAGS MATCHES "/EHsc")
		string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
	endif()
endif()

# Dependencies

if(DEM_PREBUILT_DEPS)
	# Prebuild dependency package can be built from source once for necessary configuration and
	# its targets will not appear in a build system. It is recommended for game app development.
	#set(DEMDeps_ROOT ${DEM_PREBUILT_DEPS_PATH})
	set(DEMDeps_DIR "${DEM_PREBUILT_DEPS_PATH}" CACHE INTERNAL "" FORCE) # Suppress GUI entry without DEM_ prefix as it is not grouped to DEM
	find_package(DEMDeps)
	set(DEM_DEPS_POSSIBLE_TARGETS DEMDeps::lua DEMDeps::ogg DEMDeps::theora DEMDeps::CEGUIBase-0_Static DEMDeps::CEGUIPugiXMLParser_Static DEMDeps::CEGUISILLYImageCodec_Static DEMDeps::CEGUICoreWindowRendererSet_Static DEMDeps::CEGUICommonDialogs-0_Static DEMDeps::LinearMath DEMDeps::BulletCollision DEMDeps::BulletDynamics DEMDeps::DebugUtils DEMDeps::Detour DEMDeps::DetourCrowd DEMDeps::DetourTileCache DEMDeps::Recast) # TODO: add acl, rtm, sol, TracyClient, fmt and check
	foreach(_TARGET_NAME IN LISTS DEM_DEPS_POSSIBLE_TARGETS)
		if(TARGET ${_TARGET_NAME})
			list(APPEND DEM_DEPS_TARGETS ${_TARGET_NAME})
		endif()
	endforeach()
else()
	# Dependencies are built from sources as a part of DEM engine with the same configuration and
	# appear in a build system. It is recommended for engine development and 3rd-party debugging.

	#set(DEM_DEPS_DISABLE_CXX_EXCEPTIONS ${DEM_DISABLE_CXX_EXCEPTIONS} CACHE INTERNAL "" FORCE)
	#set(DEM_DEPS_DISABLE_CXX_RTTI ${DEM_DISABLE_CXX_RTTI} CACHE INTERNAL "" FORCE)

	set(DEM_DEPS_TARGET_TYPES_TO_PROCESS STATIC_LIBRARY MODULE_LIBRARY SHARED_LIBRARY OBJECT_LIBRARY EXECUTABLE)
	set(DEM_DEPS_TARGET_TYPES_TO_EXPORT STATIC_LIBRARY MODULE_LIBRARY SHARED_LIBRARY OBJECT_LIBRARY INTERFACE_LIBRARY EXECUTABLE)
	set(DEM_DEPS_TARGET_TYPES_TO_LINK STATIC_LIBRARY MODULE_LIBRARY SHARED_LIBRARY OBJECT_LIBRARY INTERFACE_LIBRARY)
	add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/Deps" "${CMAKE_CURRENT_BINARY_DIR}/Deps")
	get_all_targets(DEM_DEPS_TARGETS "${CMAKE_CURRENT_SOURCE_DIR}/Deps")
	foreach(_TARGET_NAME IN LISTS DEM_DEPS_TARGETS)
		get_target_property(_TARGET_TYPE ${_TARGET_NAME} TYPE)
		if (${_TARGET_TYPE} IN_LIST DEM_DEPS_TARGET_TYPES_TO_LINK)
			list(APPEND DEM_DEPS_TARGETS_TO_LINK ${_TARGET_NAME})
		endif()
		if (NOT ${_TARGET_TYPE} STREQUAL "INTERFACE_LIBRARY")
			get_target_property(_TARGET_FOLDER ${_TARGET_NAME} FOLDER)
			if(_TARGET_FOLDER)
				set_target_properties(${_TARGET_NAME} PROPERTIES FOLDER "Deps/${_TARGET_FOLDER}")
			else()
				set_target_properties(${_TARGET_NAME} PROPERTIES FOLDER "Deps")
			endif()
		endif()
	endforeach()

	#???set aliases with namespace DEMDeps:: for all targets? or use namespaces DEM_DEPS_TARGETS in prebuilt case instead?
endif()

# DEMLow

include(CMake/DEMLow.cmake)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/DEM/Low/src" FILES ${DEM_L1_LOW_HEADERS} ${DEM_L1_LOW_SOURCES})
add_library(DEMLow ${DEM_L1_LOW_HEADERS} ${DEM_L1_LOW_SOURCES})
target_include_directories(DEMLow PUBLIC DEM/Low/src)
target_compile_features(DEMLow PUBLIC cxx_std_20)
target_link_libraries(DEMLow PUBLIC ${DEM_DEPS_TARGETS_TO_LINK})
target_compile_definitions(DEMLow PUBLIC "$<IF:$<BOOL:${DEM_RENDER_DEBUG}>,DEM_RENDER_DEBUG=1,DEM_RENDER_DEBUG=0>")
target_compile_definitions(DEMLow PUBLIC "DEM_CPU_PCLMULQDQ=$<BOOL:${DEM_CPU_PCLMULQDQ}>")
target_compile_options(DEMLow INTERFACE ${DEM_CPU_ARCH_FLAGS})
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
	# NB: all functions with AVX2 must be internal, so that other modules can't reuse them 
	set_source_files_properties(DEM/Low/src/Data/HRD/HRDFirstPassAVX2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
endif()
if(WIN32)
	target_compile_definitions(DEMLow PUBLIC DEM_PLATFORM_WIN32=1) # Public because app uses headers. Exclude headers when not Win32!
	target_link_libraries(DEMLow PUBLIC UxTheme.lib Secur32.lib DbgHelp.lib) # Win32 platform, window and stack trace
	target_link_libraries(DEMLow PUBLIC DXGI.lib D3D11.lib) # TODO: only when D3D11 renderer is built
	target_link_libraries(DEMLow PUBLIC D3d9.lib) # TODO: only when D3D9 renderer is built
	if(DEM_RENDER_DEBUG)
		target_link_libraries(DEMLow PUBLIC dxguid.lib) # For any D3D, WKPDID_D3DDebugObjectName

		check_include_file("d3d11_1.h" HAS_D3D11_1_H)
		check_include_file("d3d9.h" HAS_D3D9_H)
		if(HAS_D3D11_1_H)
			# ID3DUserDefinedAnnotation
			target_compile_definitions(DEMLow PUBLIC DEM_RENDER_DEBUG_D3D11_1)
		elseif(HAS_D3D9_H)
			# D3DPERF_BeginEvent, ... (DX10+ too!)
			target_compile_definitions(DEMLow PUBLIC DEM_RENDER_DEBUG_D3D9)
		else()
			# No gfx API zones
		endif()
	endif()
endif()
if(DEM_DISABLE_CXX_EXCEPTIONS)
	target_compile_definitions(DEMLow PUBLIC _HAS_EXCEPTIONS=0)
endif()
list(APPEND DEM_TARGETS DEMLow)

# DEMGame

include(CMake/DEMGame.cmake)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/DEM/Game/src" FILES ${DEM_L2_GAME_HEADERS} ${DEM_L2_GAME_SOURCES})
add_library(DEMGame ${DEM_L2_GAME_HEADERS} ${DEM_L2_GAME_SOURCES})
target_include_directories(DEMGame PUBLIC DEM/Game/src)
target_link_libraries(DEMGame DEMLow)
list(APPEND DEM_TARGETS DEMGame)

# DEMRPG

include(CMake/DEMRPG.cmake)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/DEM/RPG/src" FILES ${DEM_L3_RPG_HEADERS} ${DEM_L3_RPG_SOURCES})
add_library(DEMRPG ${DEM_L3_RPG_HEADERS} ${DEM_L3_RPG_SOURCES})
target_include_directories(DEMRPG PUBLIC DEM/RPG/src)
target_link_libraries(DEMRPG DEMGame DEMLow)
list(APPEND DEM_TARGETS DEMRPG)

# Processing common settings for all DEM targets

# HACK: empty generator expressions are used for config suffix suppression
set(DEM_LIB_DIR "${CMAKE_CURRENT_BINARY_DIR}/lib/$<$<BOOL:FALSE>:>")
set(DEM_BIN_DIR "${CMAKE_CURRENT_BINARY_DIR}/bin/$<$<BOOL:FALSE>:>")

if(MSVC)
	foreach(_TARGET_NAME IN LISTS DEM_DEPS_TARGETS)
		get_target_property(type ${_TARGET_NAME} TYPE)
		if (NOT ${type} STREQUAL "INTERFACE_LIBRARY")
			set_target_properties(${_TARGET_NAME} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
		endif()
	endforeach()
endif()

foreach(_TARGET_NAME IN LISTS DEM_TARGETS)

	set_target_properties(${_TARGET_NAME} PROPERTIES
		ARCHIVE_OUTPUT_DIRECTORY ${DEM_LIB_DIR}
		LIBRARY_OUTPUT_DIRECTORY ${DEM_LIB_DIR}
		RUNTIME_OUTPUT_DIRECTORY ${DEM_BIN_DIR}
		DEBUG_POSTFIX "_d"
	)

	foreach(_CONFIG IN LISTS CMAKE_CONFIGURATION_TYPES)
		string(TOUPPER "${_CONFIG}" _CONFIG)
		set_target_properties(${_TARGET_NAME} PROPERTIES
			ARCHIVE_OUTPUT_DIRECTORY_${_CONFIG} ${DEM_LIB_DIR}
			LIBRARY_OUTPUT_DIRECTORY_${_CONFIG} ${DEM_LIB_DIR}
			RUNTIME_OUTPUT_DIRECTORY_${_CONFIG} ${DEM_BIN_DIR}
		)
	endforeach()

	if(MSVC)
		set_target_properties(${_TARGET_NAME} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
		if(DEM_DISABLE_CXX_RTTI)
			target_compile_options(${_TARGET_NAME} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR->)
		endif()
		if(DEM_ASAN)
			target_compile_options(${_TARGET_NAME} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/fsanitize=address>)
			#!!!DBG TMP! Need to build CEGUI deps with /fsanitize=address
			target_compile_definitions(${_TARGET_NAME} PRIVATE _DISABLE_VECTOR_ANNOTATION _DISABLE_STRING_ANNOTATION)
		endif()
		target_compile_options(${_TARGET_NAME} PRIVATE
			"/Zc:__cplusplus"
			"/Zc:preprocessor" # Standard conforming preprocessor, required for __VA_OPT__
			"$<$<CONFIG:RelWithDebInfo>:/Ob2>" # CMake sets /Ob1 by default for RelWithDebInfo, preventing inlining in critical code like std::atomic, making profiling not representative
		)
	endif()

endforeach()
