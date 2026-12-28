cmake_minimum_required(VERSION 3.24)
project(gamegui_consumer LANGUAGES C CXX)

# Reuse the source trees from the CI build without sharing its CMake cache.
if(GAMEGUI_DEPS)
	file(GLOB dependencies "${GAMEGUI_DEPS}/*-src")
	foreach(dir IN LISTS dependencies)
		get_filename_component(name "${dir}" NAME)
		string(REGEX REPLACE "-src$" "" name "${name}")
		string(TOUPPER "${name}" name)
		set(FETCHCONTENT_SOURCE_DIR_${name} "${dir}" CACHE PATH "")
	endforeach()
	set(FETCHCONTENT_FULLY_DISCONNECTED ON)
endif()

set(BUILD_SHARED_LIBS ON CACHE BOOL "Host setting")
set(ZLIB_BUILD_STATIC OFF CACHE BOOL "Host setting")
set(GAMEGUI_BUILD_SAMPLE OFF)
set(GAMEGUI_BUILD_TESTS OFF)
set(GAMEGUI_DEVTOOLS OFF)
# Exercise a software-only host even on machines with OpenGL installed.
set(CMAKE_DISABLE_FIND_PACKAGE_OpenGL TRUE)
set(GAMEGUI_RENDERER_OPENGL OFF)
set(GAMEGUI_RENDERER_METAL OFF)
set(GAMEGUI_RENDERER_VULKAN OFF)
set(GAMEGUI_RENDERER_SOFTWARE ON)
if(USE_HOST_ZLIB)
	find_package(ZLIB REQUIRED)
endif()

add_subdirectory(../.. gamegui)
# A default build must skip the Luau libraries the app doesn't use.
# Check the build graph even when an earlier build left archives behind.
foreach(lib IN ITEMS Luau.Analysis Luau.CodeGen Luau.CLI.lib Luau.Config Luau.Inliner Luau.Require isocline)
	add_custom_target(unexpected_${lib}
		COMMAND "${CMAKE_COMMAND}" -E false
		COMMENT "Unexpected default build of ${lib}")
	add_dependencies(${lib} unexpected_${lib})
endforeach()

if(TARGET guiplatform OR TARGET gamegui::guiplatform OR TARGET glm::glm)
	message(FATAL_ERROR "gamegui added the disabled OpenGL renderer or its GLM dependency")
endif()
if(NOT BUILD_SHARED_LIBS OR ZLIB_BUILD_STATIC)
	message(FATAL_ERROR "gamegui changed host options")
endif()
if(NOT USE_HOST_ZLIB AND TARGET ZLIB::ZLIB)
	message(FATAL_ERROR "gamegui exported libpng's private ZLIB::ZLIB target")
endif()
find_package(ZLIB 99.0 EXACT QUIET)
if(ZLIB_FOUND)
	message(FATAL_ERROR "gamegui redirected the host's zlib version check")
endif()

add_executable(app main.cpp)
target_link_libraries(app PRIVATE gamegui::guiplatform_software)
