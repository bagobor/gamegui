# gamegui - CMake build.
#
# Third-party libraries with an upstream CMake build are downloaded at
# configure time (FetchContent) at pinned release tags. Lua and luabind are
# still built from external/, because the scripting layer is under review.
#
# The library itself currently only compiles with MSVC on Windows; on other
# platforms this file configures and builds the dependencies only, unless
# GAMEGUI_FORCE_BUILD is switched on.
cmake_minimum_required(VERSION 3.24)

project(gamegui LANGUAGES C CXX)

option(GAMEGUI_BUILD_SAMPLE "Build the guitest sample application (Windows only)" ON)
option(GAMEGUI_ENABLE_KERNING "Use FreeType kerning tables" ON)
option(GAMEGUI_FORCE_BUILD "Try to build guilib on a platform other than Windows" OFF)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(WIN32 OR GAMEGUI_FORCE_BUILD)
	set(GAMEGUI_BUILD_LIBRARY ON)
else()
	set(GAMEGUI_BUILD_LIBRARY OFF)
	message(WARNING
		"gamegui only compiles with MSVC on Windows at the moment. "
		"Configuring the third-party dependencies only; pass "
		"-DGAMEGUI_FORCE_BUILD=ON to try the library anyway.")
endif()

# ---------------------------------------------------------------------------
# Fetched dependencies
# ---------------------------------------------------------------------------
include(FetchContent)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# zlib -- declared first so libpng's find_package(ZLIB) resolves to it.
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_MINIZIP OFF CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(ZLIB
	GIT_REPOSITORY https://github.com/madler/zlib.git
	GIT_TAG        v1.3.2
	GIT_SHALLOW    TRUE
	OVERRIDE_FIND_PACKAGE)

# libpng
set(PNG_SHARED OFF CACHE BOOL "" FORCE)
set(PNG_STATIC ON CACHE BOOL "" FORCE)
set(PNG_TESTS OFF CACHE BOOL "" FORCE)
set(PNG_TOOLS OFF CACHE BOOL "" FORCE)
set(PNG_FRAMEWORK OFF CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(PNG
	GIT_REPOSITORY https://github.com/pnggroup/libpng.git
	GIT_TAG        v1.6.59
	GIT_SHALLOW    TRUE)

# FreeType -- built without optional codecs; it only rasterises TrueType here.
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
FetchContent_Declare(freetype
	GIT_REPOSITORY https://github.com/freetype/freetype.git
	GIT_TAG        VER-2-14-3
	GIT_SHALLOW    TRUE)

# glm (header only)
FetchContent_Declare(glm
	GIT_REPOSITORY https://github.com/g-truc/glm.git
	GIT_TAG        1.0.3
	GIT_SHALLOW    TRUE)

# zlib is made available first: built static-only it exports ZLIB::ZLIBSTATIC,
# while libpng links ZLIB::ZLIB.
FetchContent_MakeAvailable(ZLIB)
if(NOT TARGET ZLIB::ZLIB)
	add_library(ZLIB::ZLIB ALIAS zlibstatic)
endif()
# libpng reads the zlib version from these directories while generating
# pnglibconf.h; without them it picks up whatever zlib.h the system has.
set(ZLIB_INCLUDE_DIRS "${zlib_SOURCE_DIR};${zlib_BINARY_DIR}")

FetchContent_MakeAvailable(PNG freetype glm)

if(GAMEGUI_BUILD_SAMPLE)
	set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
	FetchContent_Declare(glfw
		GIT_REPOSITORY https://github.com/glfw/glfw.git
		GIT_TAG        3.4
		GIT_SHALLOW    TRUE)

	# efsw: file watcher used by the sample to reload scripts
	set(BUILD_TEST_APP OFF CACHE BOOL "" FORCE)
	set(EFSW_INSTALL OFF CACHE BOOL "" FORCE)
	FetchContent_Declare(efsw
		GIT_REPOSITORY https://github.com/SpartanJ/efsw.git
		GIT_TAG        1.7.3
		GIT_SHALLOW    TRUE)

	FetchContent_MakeAvailable(glfw efsw)
endif()

# ---------------------------------------------------------------------------
# In-tree dependencies: Lua 5.3 and the boost-free luabind fork
# ---------------------------------------------------------------------------
file(GLOB LUA_SOURCES CONFIGURE_DEPENDS external/lua/*.c)
list(FILTER LUA_SOURCES EXCLUDE REGEX "/(lua|luac)\\.c$")
add_library(lua STATIC ${LUA_SOURCES})
target_include_directories(lua PUBLIC external/lua)
if(MSVC)
	target_compile_definitions(lua PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(UNIX)
	target_compile_definitions(lua PRIVATE LUA_USE_POSIX)
endif()

# Same source list as the Visual Studio project (headertest.cpp and
# operator.cpp are not part of the library).
set(LUABIND_SOURCES)
foreach(name
		class class_info class_registry class_rep create_class error
		exception_handler function function_introspection inheritance
		link_compatibility object_rep open pcall scope set_package_preload
		stack_content_by_name weak_ref wrapper_base)
	list(APPEND LUABIND_SOURCES external/luabind/src/${name}.cpp)
endforeach()
add_library(luabind STATIC ${LUABIND_SOURCES})
target_include_directories(luabind PUBLIC external/luabind)
target_link_libraries(luabind PUBLIC lua)
if(MSVC)
	target_compile_definitions(luabind PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
	# Clang rejects an unused partial specialisation in detail/meta.hpp by default.
	target_compile_options(luabind PUBLIC -Wno-unusable-partial-specialization)
endif()

set_target_properties(lua luabind PROPERTIES FOLDER "Externals")

# ---------------------------------------------------------------------------
# gamegui
# ---------------------------------------------------------------------------
if(GAMEGUI_BUILD_LIBRARY)
	file(GLOB GUILIB_SOURCES CONFIGURE_DEPENDS
		src/guilib/*.cpp src/guilib/*.h
		src/guilib/src/*.cpp src/guilib/src/*.h
		src/guilib/src/utf8/*.h
		src/guilib/xml/*.cpp src/guilib/xml/*.h src/guilib/xml/*.inl)
	add_library(guilib STATIC ${GUILIB_SOURCES})
	target_include_directories(guilib
		PUBLIC  src external
		PRIVATE src/guilib)
	target_link_libraries(guilib PUBLIC luabind lua freetype)
	target_precompile_headers(guilib PRIVATE src/guilib/stdafx.h)
	target_compile_definitions(guilib PRIVATE
		_CRT_SECURE_NO_WARNINGS _SCL_SECURE_NO_WARNINGS
		$<$<BOOL:${GAMEGUI_ENABLE_KERNING}>:GUI_KERNING_ENABLED>)

	if(WIN32)
		file(GLOB GUIPLATFORM_SOURCES CONFIGURE_DEPENDS
			src/guiplatform/*.cpp src/guiplatform/*.h
			src/guiplatform/src/*.cpp src/guiplatform/src/*.h)
		add_library(guiplatform STATIC ${GUIPLATFORM_SOURCES})
		target_include_directories(guiplatform
			PUBLIC  src external
			PRIVATE src/guiplatform)
		target_link_libraries(guiplatform PUBLIC guilib glm::glm png_static opengl32 glu32)
		target_precompile_headers(guiplatform PRIVATE src/guiplatform/stdafx.h)
		target_compile_definitions(guiplatform PRIVATE _CRT_SECURE_NO_WARNINGS)

		if(GAMEGUI_BUILD_SAMPLE)
			file(GLOB GUITEST_SOURCES CONFIGURE_DEPENDS
				app/win32/guitest/*.cpp app/win32/guitest/*.h
				app/win32/common/*.h)
			add_executable(guitest ${GUITEST_SOURCES})
			target_link_libraries(guitest PRIVATE guilib guiplatform glfw efsw)
			target_compile_definitions(guitest PRIVATE
				_CRT_SECURE_NO_DEPRECATE STRSAFE_NO_DEPRECATE)
			# The sample loads its data relative to bin/.
			set_target_properties(guitest PROPERTIES
				VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
				FOLDER "Applications")
			set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT guitest)
		endif()
	endif()
endif()
