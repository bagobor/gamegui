# gamegui - CMake build.
#
# Third-party libraries with an upstream CMake build are downloaded at
# configure time (FetchContent) at pinned release tags. Scripting uses Luau
# with LuaBridge3 as the binding layer; both are fetched as well.
#
# guilib, the OpenGL renderer (guiplatform) and the guitest sample build on
# Windows, macOS and Linux; the Metal renderer on Apple platforms; the Vulkan
# renderer wherever the Vulkan headers and loader are installed; the software
# renderer everywhere.
cmake_minimum_required(VERSION 3.24)

project(gamegui LANGUAGES C CXX)

option(GAMEGUI_BUILD_SAMPLE "Build the guitest sample application" ON)
option(GAMEGUI_BUILD_TESTS "Build the headless tests" ON)
# Extra render devices next to the OpenGL one. Metal builds on Apple
# platforms. Vulkan builds wherever the Vulkan headers and loader are found
# (the Vulkan SDK, or the distribution's packages); AUTO skips it otherwise.
if(APPLE)
	option(GAMEGUI_RENDERER_METAL "Build the Metal render device" ON)
	if(GAMEGUI_RENDERER_METAL)
		# Before any dependency is added, so every directory knows the language.
		enable_language(OBJC)
		enable_language(OBJCXX)
	endif()
else()
	set(GAMEGUI_RENDERER_METAL OFF CACHE BOOL "Build the Metal render device (Apple only)" FORCE)
endif()
set(GAMEGUI_RENDERER_VULKAN AUTO CACHE STRING "Build the Vulkan render device: ON, OFF or AUTO")
set_property(CACHE GAMEGUI_RENDERER_VULKAN PROPERTY STRINGS ON OFF AUTO)
option(GAMEGUI_RENDERER_SOFTWARE "Build the software (CPU) render device" ON)
# guidevtools: a server on 127.0.0.1 that lets Chrome DevTools and test
# clients inspect and drive a running GUI. A host links it on purpose.
option(GAMEGUI_DEVTOOLS "Build the DevTools server" ON)
# A warning in gamegui's own code fails the build when gamegui is the project
# being built. Inside another project (add_subdirectory, FetchContent) it only
# prints: a compiler newer than the ones CI has must not break that build.
# cmake --compile-no-warning-as-error turns it off for one build tree.
option(GAMEGUI_WARNINGS_AS_ERRORS "Fail the build on a warning in gamegui's own code" ${PROJECT_IS_TOP_LEVEL})
# Sanitizers, for Clang and GCC: -DGAMEGUI_SANITIZERS=address,undefined. Every
# target is built with them, the fetched libraries included, so no container
# crosses from checked code into unchecked code. A report ends the program,
# and so fails the test that made it.
set(GAMEGUI_SANITIZERS "" CACHE STRING "Sanitizers to build everything with, e.g. address,undefined")
if(GAMEGUI_SANITIZERS)
	if(MSVC)
		message(FATAL_ERROR "GAMEGUI_SANITIZERS needs Clang or GCC")
	endif()
	add_compile_options(-fsanitize=${GAMEGUI_SANITIZERS} -fno-sanitize-recover=all -fno-omit-frame-pointer)
	add_link_options(-fsanitize=${GAMEGUI_SANITIZERS})
endif()

# The browser build (emcmake cmake ...) is the playground of the project's
# site: guilib, the software render device and app/web, as WebAssembly. There
# is no window to open, so the sample, the tests and the GPU devices are left
# out. web/build.sh runs it and puts the site together.
if(EMSCRIPTEN)
	set(GAMEGUI_BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
	set(GAMEGUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
	set(GAMEGUI_RENDERER_VULKAN OFF CACHE STRING "" FORCE)
	set(GAMEGUI_RENDERER_SOFTWARE ON CACHE BOOL "" FORCE)
	set(GAMEGUI_DEVTOOLS OFF CACHE BOOL "" FORCE)
	# Luau reports script errors with C++ exceptions; WebAssembly's own
	# exception handling costs nothing until one is thrown.
	add_compile_options(-fwasm-exceptions)
	add_link_options(-fwasm-exceptions)
endif()

# LuaBridge3 and Luau need C++17.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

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

# nlohmann/json (header only), for the DevTools server alone
if(GAMEGUI_DEVTOOLS)
	FetchContent_Declare(nlohmann_json
		GIT_REPOSITORY https://github.com/nlohmann/json.git
		GIT_TAG        v3.12.0
		GIT_SHALLOW    TRUE)
	FetchContent_MakeAvailable(nlohmann_json)
endif()

# ---------------------------------------------------------------------------
# Scripting: Luau VM + compiler, LuaBridge3 (header only)
# ---------------------------------------------------------------------------
# Luau is pinned to the release LuaBridge3 is tested against.
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(luau
	GIT_REPOSITORY https://github.com/luau-lang/luau.git
	GIT_TAG        0.743
	GIT_SHALLOW    TRUE)

# Only the headers are used, so LuaBridge3's own CMake project (tests,
# benchmarks, submodules) is skipped by pointing SOURCE_SUBDIR at a directory
# without a CMakeLists.txt.
FetchContent_Declare(luabridge3
	GIT_REPOSITORY https://github.com/kunitoki/LuaBridge3.git
	GIT_TAG        3.0-rc16
	GIT_SHALLOW    TRUE
	GIT_SUBMODULES ""
	SOURCE_SUBDIR  Documentation)

# Clay (header only) solves the layouts. Its own CMake project needs a newer
# CMake and builds examples, so it is skipped the same way as LuaBridge3's.
FetchContent_Declare(clay
	GIT_REPOSITORY https://github.com/nicbarker/clay.git
	GIT_TAG        v0.14
	GIT_SHALLOW    TRUE
	SOURCE_SUBDIR  cmake)

# cpp-props-nonintrusive (header only) describes window properties for the
# PropertyList control without changing the window classes.
FetchContent_Declare(props
	GIT_REPOSITORY https://github.com/bagobor/cpp-props-nonintrusive.git
	GIT_TAG        51268d6c5eda864ceed6247cd5de2f63a05e1b80)

# UTF8-CPP (header only) converts between UTF-8 and UTF-16 and replaces bytes
# that are not UTF-8. Its own CMake project adds install rules, so it is
# skipped the same way as LuaBridge3's.
FetchContent_Declare(utfcpp
	GIT_REPOSITORY https://github.com/nemtrif/utfcpp.git
	GIT_TAG        v5.0.0
	GIT_SHALLOW    TRUE
	SOURCE_SUBDIR  source/utf8)

FetchContent_MakeAvailable(luau luabridge3 clay props utfcpp)

# Skribidi lays text out: HarfBuzz shapes it (kerning, ligatures, marks,
# complex scripts), SheenBidi orders mixed left-to-right and right-to-left
# runs, libunibreak and budouxc find where lines may break. Their own CMake
# projects link the static MSVC runtime and turn warnings into errors, so
# only their sources are fetched (SOURCE_SUBDIR names a folder without a
# CMakeLists.txt) and built below as plain static libraries.
FetchContent_Declare(skribidi
	GIT_REPOSITORY https://github.com/memononen/Skribidi.git
	GIT_TAG        dee63d6ba76aeddd49dea6d1b2508cf9aa391f46
	SOURCE_SUBDIR  include)
FetchContent_Declare(harfbuzz
	GIT_REPOSITORY https://github.com/harfbuzz/harfbuzz.git
	GIT_TAG        11.0.0
	GIT_SHALLOW    TRUE
	SOURCE_SUBDIR  docs)
FetchContent_Declare(sheenbidi
	GIT_REPOSITORY https://github.com/Tehreer/SheenBidi.git
	GIT_TAG        83f77108a2873600283f6da4b326a2dca7a3a7a6
	SOURCE_SUBDIR  Headers)
FetchContent_Declare(libunibreak
	URL            https://github.com/adah1972/libunibreak/archive/refs/tags/libunibreak_6_1.zip
	URL_HASH       SHA256=aac9906dc27a0e28b660e2c8bef1d51a7283025595bb0a14119575a2ec5c057c
	SOURCE_SUBDIR  doc)
FetchContent_Declare(budouxc
	GIT_REPOSITORY https://github.com/memononen/budouxc.git
	GIT_TAG        a044d49afc654117fac7623fff15bec15943270c
	SOURCE_SUBDIR  models)
FetchContent_MakeAvailable(skribidi harfbuzz sheenbidi libunibreak budouxc)

set(GAMEGUI_QUIET_C "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")
set(GAMEGUI_QUIET_CXX "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")

# HarfBuzz in one translation unit, with no optional backends.
add_library(gamegui_harfbuzz STATIC "${harfbuzz_SOURCE_DIR}/src/harfbuzz.cc")
target_include_directories(gamegui_harfbuzz SYSTEM PUBLIC "${harfbuzz_SOURCE_DIR}/src")
target_compile_options(gamegui_harfbuzz PRIVATE ${GAMEGUI_QUIET_CXX}
	$<$<CXX_COMPILER_ID:MSVC>:/bigobj>)
# Skribidi opens the system emoji font with hb_blob_create_from_file. Without
# mmap, HarfBuzz reads the whole file into the heap, once per font that uses
# it: Apple Color Emoji is 192 MB. With mmap it maps the file and the system
# pages in only the glyphs drawn. Windows maps files without these defines; a
# web page has no system fonts. A target without mmap keeps the heap copy.
#
# A mapped file must not shrink while it is mapped: reading a page past its new
# end raises SIGBUS. macOS keeps system fonts on a read-only volume, and Linux
# packages replace a font with a new file (the old one stays mapped); copying a
# smaller font over the same file while an app runs would crash it, as it would
# any program that maps its fonts. emoji_test checks that the font is mapped
# where it can measure the heap: macOS and glibc, without ASan, with a system
# emoji font. It skips on Windows, musl and ASan builds.
if(NOT WIN32 AND NOT EMSCRIPTEN)
	include(CheckIncludeFile)
	include(CheckSymbolExists)
	check_symbol_exists(mmap "sys/mman.h" GAMEGUI_HAVE_MMAP)
	check_include_file(unistd.h GAMEGUI_HAVE_UNISTD_H)
	if(GAMEGUI_HAVE_MMAP AND GAMEGUI_HAVE_UNISTD_H)
		target_compile_definitions(gamegui_harfbuzz PRIVATE HAVE_MMAP=1 HAVE_SYS_MMAN_H=1 HAVE_UNISTD_H=1)
	endif()
endif()

add_library(gamegui_sheenbidi STATIC "${sheenbidi_SOURCE_DIR}/Source/SheenBidi.c")
target_compile_definitions(gamegui_sheenbidi PRIVATE SB_CONFIG_UNITY)
target_include_directories(gamegui_sheenbidi
	SYSTEM PUBLIC "${sheenbidi_SOURCE_DIR}/Headers"
	PRIVATE "${sheenbidi_SOURCE_DIR}/Source")
target_compile_options(gamegui_sheenbidi PRIVATE ${GAMEGUI_QUIET_C})

file(GLOB GAMEGUI_UNIBREAK_SOURCES "${libunibreak_SOURCE_DIR}/src/*.c")
list(FILTER GAMEGUI_UNIBREAK_SOURCES EXCLUDE REGEX "/tests\\.c$")
add_library(gamegui_unibreak STATIC ${GAMEGUI_UNIBREAK_SOURCES})
target_include_directories(gamegui_unibreak SYSTEM PUBLIC "${libunibreak_SOURCE_DIR}/src")
target_compile_options(gamegui_unibreak PRIVATE ${GAMEGUI_QUIET_C})
if(GAMEGUI_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "Clang")
	# libunibreak calls its UTF-8, UTF-16 and UTF-32 readers through one
	# pointer type that takes const void*, which Clang's function sanitizer
	# reports at every call. The call is the library's own design.
	target_compile_options(gamegui_unibreak PRIVATE -fno-sanitize=function)
endif()

add_library(gamegui_budoux STATIC "${budouxc_SOURCE_DIR}/src/budoux.c")
target_include_directories(gamegui_budoux SYSTEM PUBLIC "${budouxc_SOURCE_DIR}/include")
target_compile_options(gamegui_budoux PRIVATE ${GAMEGUI_QUIET_C})

file(GLOB GAMEGUI_SKRIBIDI_SOURCES "${skribidi_SOURCE_DIR}/src/*.c")
# included by skb_layout.c, not built on its own
list(FILTER GAMEGUI_SKRIBIDI_SOURCES EXCLUDE REGEX "/emoji_presentation_scanner\\.c$")
add_library(gamegui_skribidi STATIC ${GAMEGUI_SKRIBIDI_SOURCES})
target_include_directories(gamegui_skribidi
	SYSTEM PUBLIC "${skribidi_SOURCE_DIR}/include"
	PRIVATE "${skribidi_SOURCE_DIR}/src")
set_target_properties(gamegui_skribidi PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS ON)
target_compile_options(gamegui_skribidi PRIVATE ${GAMEGUI_QUIET_C})
target_link_libraries(gamegui_skribidi PRIVATE gamegui_harfbuzz gamegui_sheenbidi gamegui_unibreak gamegui_budoux)
if(NOT WIN32)
	target_link_libraries(gamegui_skribidi PUBLIC m)
endif()

add_library(luabridge3 INTERFACE)
target_include_directories(luabridge3 SYSTEM INTERFACE "${luabridge3_SOURCE_DIR}/Source")
target_link_libraries(luabridge3 INTERFACE Luau.VM)

# ---------------------------------------------------------------------------
# gamegui
# ---------------------------------------------------------------------------
# The warning level of gamegui's own targets. The libraries fetched above
# build with their warnings off (GAMEGUI_QUIET_C/CXX) or as their own projects
# set them.
#
# Left out, with the number of places Clang finds today: -Wold-style-cast
# (716), -Wsign-conversion (128), -Wfloat-equal (98), -Wdouble-promotion (67)
# and int to float conversions (59).
set(GAMEGUI_WARNING_FLAGS)
if(MSVC)
	# C4702 (unreachable code) is off: LuaBridge3's templates raise it in the
	# code generator, where a system header's warning level does not reach
	list(APPEND GAMEGUI_WARNING_FLAGS /W4 /wd4702)
else()
	list(APPEND GAMEGUI_WARNING_FLAGS
		-Wall -Wextra -Wpedantic
		-Wshadow -Wcast-qual -Wcast-align -Wformat=2 -Wundef
		-Wimplicit-fallthrough -Wmissing-declarations)
	# for C++ only: clay_shim.c is C
	foreach(flag -Wsuggest-override -Wnon-virtual-dtor -Woverloaded-virtual
			-Wextra-semi -Wzero-as-null-pointer-constant)
		list(APPEND GAMEGUI_WARNING_FLAGS $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${flag}>)
	endforeach()
	if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
		# -Wshadow-all brings Clang's -Wshadow level with GCC's.
		# -Wnull-dereference is here because GCC's reports paths that
		# cannot happen; the conversions are the ones MSVC's /W4 reports
		list(APPEND GAMEGUI_WARNING_FLAGS
			-Wshadow-all -Wnull-dereference -Wunreachable-code -Wmissing-prototypes
			-Wcomma -Wrange-loop-analysis -Wheader-hygiene
			-Wunused-member-function -Wdeprecated
			-Wshorten-64-to-32 -Wimplicit-int-conversion -Wfloat-conversion)
	endif()
endif()
# The headers of the fetched libraries are system headers to gamegui's
# targets: the warning set is for gamegui's own code.
function(gamegui_system_headers)
	foreach(target ${ARGN})
		if(NOT TARGET ${target})
			continue()
		endif()
		get_target_property(aliased ${target} ALIASED_TARGET)
		if(aliased)
			set(target ${aliased})
		endif()
		get_target_property(dirs ${target} INTERFACE_INCLUDE_DIRECTORIES)
		if(dirs)
			set_property(TARGET ${target} APPEND PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${dirs}")
		endif()
	endforeach()
endfunction()
gamegui_system_headers(Luau.VM Luau.Compiler Luau.Common Luau.Ast Luau.Bytecode
	freetype png_static zlibstatic glm props::props efsw glfw nlohmann_json)

function(gamegui_warnings target)
	target_compile_options(${target} PRIVATE ${GAMEGUI_WARNING_FLAGS})
	if(MSVC)
		# fopen, getenv and the like are not deprecated outside MSVC's CRT
		target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
	endif()
	set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR ${GAMEGUI_WARNINGS_AS_ERRORS})
endfunction()

file(GLOB GUILIB_SOURCES CONFIGURE_DEPENDS
	src/guilib/*.cpp src/guilib/*.h
	src/guilib/src/*.cpp src/guilib/src/*.h
	src/guilib/xml/*.cpp src/guilib/xml/*.h src/guilib/xml/*.inl)
# clay_shim.c is the only file that includes clay.h. It is C: clay.h does not
# compile as C++ below C++20, and guilib is C++17.
set(GUILIB_CLAY_SHIM src/guilib/src/clay_shim.c src/guilib/src/clay_shim.h)
add_library(guilib STATIC ${GUILIB_SOURCES} ${GUILIB_CLAY_SHIM})
gamegui_warnings(guilib)
target_include_directories(guilib
	PUBLIC  src
	PRIVATE src/guilib ${clay_SOURCE_DIR})
# utils.cpp is the only file that includes utf8.h
target_include_directories(guilib SYSTEM PRIVATE ${utfcpp_SOURCE_DIR}/source)
set_source_files_properties(src/guilib/src/clay_shim.c PROPERTIES
	SKIP_PRECOMPILE_HEADERS ON
	COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")
# the XML parser is pugixml 0.x, kept as it came: no warnings from it
set_source_files_properties(src/guilib/xml/xml.cpp PROPERTIES
	COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")
set_target_properties(guilib PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
target_link_libraries(guilib PUBLIC luabridge3 Luau.VM Luau.Compiler freetype props::props)
# png_static: the pictures of colour emoji fonts (sbix, CBDT) are PNGs
target_link_libraries(guilib PRIVATE gamegui_skribidi gamegui_harfbuzz gamegui_unibreak png_static)
# textshaper.cpp sets what Skribidi matches a fallback font by
target_include_directories(guilib SYSTEM PRIVATE "${skribidi_SOURCE_DIR}/src")
target_precompile_headers(guilib PRIVATE src/guilib/stdafx.h)
if(MSVC)
	# The binding file instantiates more templates than a default object file holds.
	target_compile_options(guilib PRIVATE /bigobj)
endif()
target_compile_definitions(guilib PRIVATE
	_CRT_SECURE_NO_WARNINGS _SCL_SECURE_NO_WARNINGS)

# Code every render device shares: PNG decoding, pixel format conversion and
# the quad vertex layout.
add_library(guiplatform_common STATIC
	src/guiplatform/common/image_decode.cpp
	src/guiplatform/common/image_decode.h
	src/guiplatform/common/quad_vertices.h)
gamegui_warnings(guiplatform_common)
target_include_directories(guiplatform_common PUBLIC src)
target_link_libraries(guiplatform_common PUBLIC guilib png_static)

# The OpenGL renderer: OpenGL 3.3 core profile, on whatever context the
# application makes current.
if(NOT EMSCRIPTEN)
file(GLOB GUIPLATFORM_SOURCES CONFIGURE_DEPENDS
	src/guiplatform/stdafx.cpp src/guiplatform/stdafx.h
	src/guiplatform/renderer_ogl.h
	src/guiplatform/src/*.cpp src/guiplatform/src/*.h)
add_library(guiplatform STATIC ${GUIPLATFORM_SOURCES})
gamegui_warnings(guiplatform)
target_include_directories(guiplatform
	PUBLIC  src
	PRIVATE src/guiplatform)
target_link_libraries(guiplatform PUBLIC guilib glm::glm guiplatform_common)
if(WIN32)
	# Windows ships no core profile header; external/GL has the Khronos one.
	target_include_directories(guiplatform PUBLIC external)
	target_link_libraries(guiplatform PUBLIC opengl32)
else()
	find_package(OpenGL REQUIRED)
	target_link_libraries(guiplatform PUBLIC OpenGL::GL)
endif()
target_precompile_headers(guiplatform PRIVATE src/guiplatform/stdafx.h)
target_compile_definitions(guiplatform PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# The Metal renderer: the application passes its MTLDevice and, each frame,
# the render command encoder to draw with.
if(GAMEGUI_RENDERER_METAL)
	add_library(guiplatform_metal STATIC
		src/guiplatform/renderer_metal.h
		src/guiplatform/metal/renderer_metal.mm)
	gamegui_warnings(guiplatform_metal)
	target_include_directories(guiplatform_metal PUBLIC src)
	target_link_libraries(guiplatform_metal PUBLIC guilib guiplatform_common "-framework Metal" "-framework Foundation")
	target_compile_options(guiplatform_metal PRIVATE -fobjc-arc)
endif()

# The Vulkan renderer: the application passes its device, queue and render
# pass and, each frame, the command buffer to record into. The shaders are
# compiled SPIR-V in src/guiplatform/vulkan/gui_shaders_spv.h (regenerate it
# with src/guiplatform/vulkan/shaders/compile.sh).
set(GAMEGUI_HAS_VULKAN OFF)
if(NOT GAMEGUI_RENDERER_VULKAN STREQUAL "OFF")
	if(GAMEGUI_RENDERER_VULKAN STREQUAL "ON")
		find_package(Vulkan REQUIRED)
	else()
		find_package(Vulkan QUIET)
	endif()
	if(Vulkan_FOUND)
		set(GAMEGUI_HAS_VULKAN ON)
		add_library(guiplatform_vulkan STATIC
			src/guiplatform/renderer_vulkan.h
			src/guiplatform/vulkan/renderer_vulkan.cpp
			src/guiplatform/vulkan/gui_shaders_spv.h)
		gamegui_warnings(guiplatform_vulkan)
		if(NOT MSVC)
			# Vulkan's own idiom, a structure made from its type alone
			# (VkBufferCreateInfo info = { VK_STRUCTURE_TYPE_... };), is not a slip
			target_compile_options(guiplatform_vulkan PRIVATE -Wno-missing-field-initializers)
		endif()
		target_include_directories(guiplatform_vulkan PUBLIC src)
		target_link_libraries(guiplatform_vulkan PUBLIC guilib guiplatform_common Vulkan::Vulkan)
		target_compile_definitions(guiplatform_vulkan PRIVATE _CRT_SECURE_NO_WARNINGS)
	else()
		message(STATUS "Vulkan not found: the Vulkan render device is not built")
	endif()
endif()

# The software renderer: plain C++ that draws into a pixel buffer the
# application owns; no graphics API.
if(GAMEGUI_RENDERER_SOFTWARE)
	add_library(guiplatform_software STATIC
		src/guiplatform/renderer_software.h
		src/guiplatform/software/renderer_software.cpp)
	gamegui_warnings(guiplatform_software)
	target_include_directories(guiplatform_software PUBLIC src)
	target_link_libraries(guiplatform_software PUBLIC guilib guiplatform_common)
	target_compile_definitions(guiplatform_software PRIVATE _CRT_SECURE_NO_WARNINGS)
	# The per-pixel loops fuse multiply-adds by hand where the NEON ones
	# do; GCC fusing others on its own would round the two apart.
	if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_compile_options(guiplatform_software PRIVATE -ffp-contract=off)
	endif()
endif()

# The DevTools server: its own WebSocket server on 127.0.0.1, on a
# background thread, that speaks a subset of the Chrome DevTools Protocol.
if(GAMEGUI_DEVTOOLS AND NOT EMSCRIPTEN)
	find_package(Threads REQUIRED)
	file(GLOB GUIDEVTOOLS_SOURCES CONFIGURE_DEPENDS
		src/guidevtools/*.cpp src/guidevtools/*.h)
	add_library(guidevtools STATIC ${GUIDEVTOOLS_SOURCES})
	gamegui_warnings(guidevtools)
	target_include_directories(guidevtools
		PUBLIC  src
		PRIVATE src/guidevtools)
	target_link_libraries(guidevtools PUBLIC guilib)
	# no public header of guidevtools includes nlohmann/json; libpng
	# encodes Page.captureScreenshot's frames
	target_link_libraries(guidevtools PRIVATE nlohmann_json::nlohmann_json png_static Threads::Threads)
	if(WIN32)
		target_link_libraries(guidevtools PRIVATE ws2_32)
	endif()
endif()

if(GAMEGUI_BUILD_SAMPLE)
	file(GLOB GUITEST_SOURCES CONFIGURE_DEPENDS
		app/guitest/*.cpp app/guitest/*.h
		app/common/*.h)
	list(FILTER GUITEST_SOURCES EXCLUDE REGEX "graphics_(vulkan|software)\\.cpp$")
	add_executable(guitest ${GUITEST_SOURCES})
	gamegui_warnings(guitest)
	target_link_libraries(guitest PRIVATE guilib guiplatform glfw efsw)
	if(APPLE)
		target_sources(guitest PRIVATE app/guitest/ime_cocoa.mm)
		set_source_files_properties(app/guitest/ime_cocoa.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
		target_link_libraries(guitest PRIVATE "-framework Cocoa")
	endif()
	if(GAMEGUI_RENDERER_METAL)
		target_sources(guitest PRIVATE app/guitest/graphics_metal.mm)
		set_source_files_properties(app/guitest/graphics_metal.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
		target_link_libraries(guitest PRIVATE guiplatform_metal "-framework QuartzCore" "-framework Cocoa")
		target_compile_definitions(guitest PRIVATE GAMEGUI_HAS_METAL=1)
	endif()
	if(GAMEGUI_HAS_VULKAN)
		target_sources(guitest PRIVATE app/guitest/graphics_vulkan.cpp)
		if(NOT MSVC)
			# the same Vulkan idiom as in guiplatform_vulkan
			set_source_files_properties(app/guitest/graphics_vulkan.cpp PROPERTIES
				COMPILE_OPTIONS -Wno-missing-field-initializers)
		endif()
		target_link_libraries(guitest PRIVATE guiplatform_vulkan)
		target_compile_definitions(guitest PRIVATE GAMEGUI_HAS_VULKAN=1)
	endif()
	if(GAMEGUI_RENDERER_SOFTWARE)
		target_sources(guitest PRIVATE app/guitest/graphics_software.cpp)
		target_link_libraries(guitest PRIVATE guiplatform_software)
		target_compile_definitions(guitest PRIVATE GAMEGUI_HAS_SOFTWARE=1)
	endif()
	if(TARGET guidevtools)
		# guitest --devtools
		target_link_libraries(guitest PRIVATE guidevtools)
		target_compile_definitions(guitest PRIVATE GAMEGUI_HAS_DEVTOOLS=1)
	endif()
	target_compile_definitions(guitest PRIVATE
		_CRT_SECURE_NO_WARNINGS _CRT_SECURE_NO_DEPRECATE STRSAFE_NO_DEPRECATE
		# Where the sample looks for its data when ./data is not there.
		GAMEGUI_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/bin/data")
	set_target_properties(guitest PROPERTIES
		VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
		FOLDER "Applications")
	set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT guitest)
endif()

# The playground's WebAssembly module: playground.js, .wasm and .data (the
# GUI data the layouts use, packed as /data).
if(EMSCRIPTEN)
	add_executable(playground app/web/playground.cpp)
	gamegui_warnings(playground)
	# the functions the page calls are declared nowhere in C++
	set_source_files_properties(app/web/playground.cpp PROPERTIES
		COMPILE_OPTIONS -Wno-missing-prototypes)
	target_link_libraries(playground PRIVATE guilib guiplatform_software)
	set(PLAYGROUND_DATA "${CMAKE_CURRENT_SOURCE_DIR}/bin/data")
	target_link_options(playground PRIVATE
		-sMODULARIZE=1 -sEXPORT_NAME=createGameGui
		-sENVIRONMENT=worker
		-sALLOW_MEMORY_GROWTH=1
		-sEXPORTED_RUNTIME_METHODS=ccall,cwrap,HEAPU8,UTF8ToString
		"SHELL:--preload-file ${PLAYGROUND_DATA}/base@/data/base"
		"SHELL:--preload-file ${PLAYGROUND_DATA}/font@/data/font"
		"SHELL:--preload-file ${PLAYGROUND_DATA}/imageset@/data/imageset"
		"SHELL:--preload-file ${PLAYGROUND_DATA}/scheme@/data/scheme"
		"SHELL:--preload-file ${PLAYGROUND_DATA}/guitest@/data/guitest")
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(GAMEGUI_BUILD_TESTS)
	enable_testing()
	add_executable(script_test tests/script_test.cpp)
	gamegui_warnings(script_test)
	target_include_directories(script_test PRIVATE src/guilib)
	target_link_libraries(script_test PRIVATE guilib)
	add_test(NAME script_test COMMAND script_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(clay_shim_test tests/clay_shim_test.cpp)
	gamegui_warnings(clay_shim_test)
	target_include_directories(clay_shim_test PRIVATE src/guilib)
	target_link_libraries(clay_shim_test PRIVATE guilib)
	add_test(NAME clay_shim_test COMMAND clay_shim_test)

	add_executable(layout_test tests/layout_test.cpp)
	gamegui_warnings(layout_test)
	target_include_directories(layout_test PRIVATE src/guilib)
	target_link_libraries(layout_test PRIVATE guilib)
	add_test(NAME layout_test COMMAND layout_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(propertylist_test tests/propertylist_test.cpp)
	gamegui_warnings(propertylist_test)
	target_include_directories(propertylist_test PRIVATE src/guilib)
	target_link_libraries(propertylist_test PRIVATE guilib)
	add_test(NAME propertylist_test COMMAND propertylist_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(controls_test tests/controls_test.cpp)
	gamegui_warnings(controls_test)
	target_include_directories(controls_test PRIVATE src/guilib)
	target_link_libraries(controls_test PRIVATE guilib)
	add_test(NAME controls_test COMMAND controls_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(input_test tests/input_test.cpp)
	target_include_directories(input_test PRIVATE src/guilib)
	target_link_libraries(input_test PRIVATE guilib)
	add_test(NAME input_test COMMAND input_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(system_test tests/system_test.cpp)
	gamegui_warnings(system_test)
	target_include_directories(system_test PRIVATE src/guilib)
	target_link_libraries(system_test PRIVATE guilib)
	add_test(NAME system_test COMMAND system_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(transition_test tests/transition_test.cpp)
	gamegui_warnings(transition_test)
	target_include_directories(transition_test PRIVATE src/guilib)
	target_link_libraries(transition_test PRIVATE guilib)
	add_test(NAME transition_test COMMAND transition_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(style_test tests/style_test.cpp)
	gamegui_warnings(style_test)
	target_include_directories(style_test PRIVATE src/guilib)
	target_link_libraries(style_test PRIVATE guilib)
	add_test(NAME style_test COMMAND style_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(animator_test tests/animator_test.cpp)
	target_include_directories(animator_test PRIVATE src/guilib)
	target_link_libraries(animator_test PRIVATE guilib)
	add_test(NAME animator_test COMMAND animator_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(render_props_test tests/render_props_test.cpp)
	target_include_directories(render_props_test PRIVATE src/guilib)
	target_link_libraries(render_props_test PRIVATE guilib)
	add_test(NAME render_props_test COMMAND render_props_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	# timings, run by hand: tests/style_bench.cpp says how
	add_executable(style_bench tests/style_bench.cpp)
	target_include_directories(style_bench PRIVATE src/guilib)
	target_link_libraries(style_bench PRIVATE guilib)

	add_executable(property_table_test tests/property_table_test.cpp)
	gamegui_warnings(property_table_test)
	target_include_directories(property_table_test PRIVATE src/guilib)
	target_link_libraries(property_table_test PRIVATE guilib)
	add_test(NAME property_table_test COMMAND property_table_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(states_test tests/states_test.cpp)
	gamegui_warnings(states_test)
	target_include_directories(states_test PRIVATE src/guilib)
	target_link_libraries(states_test PRIVATE guilib)
	add_test(NAME states_test COMMAND states_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(draw_cache_test tests/draw_cache_test.cpp)
	gamegui_warnings(draw_cache_test)
	target_include_directories(draw_cache_test PRIVATE src/guilib)
	target_link_libraries(draw_cache_test PRIVATE guilib)
	add_test(NAME draw_cache_test COMMAND draw_cache_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	add_executable(automation_test tests/automation_test.cpp)
	gamegui_warnings(automation_test)
	target_include_directories(automation_test PRIVATE src/guilib)
	target_link_libraries(automation_test PRIVATE guilib)
	add_test(NAME automation_test COMMAND automation_test
		${CMAKE_CURRENT_SOURCE_DIR}/bin/data ${CMAKE_CURRENT_SOURCE_DIR}/tests/data)

	add_executable(selector_test tests/selector_test.cpp)
	gamegui_warnings(selector_test)
	target_include_directories(selector_test PRIVATE src/guilib)
	target_link_libraries(selector_test PRIVATE guilib)
	add_test(NAME selector_test COMMAND selector_test
		${CMAKE_CURRENT_SOURCE_DIR}/bin/data ${CMAKE_CURRENT_SOURCE_DIR}/tests/data)

	add_executable(virtuallist_test tests/virtuallist_test.cpp)
	gamegui_warnings(virtuallist_test)
	target_include_directories(virtuallist_test PRIVATE src/guilib)
	target_link_libraries(virtuallist_test PRIVATE guilib)
	add_test(NAME virtuallist_test COMMAND virtuallist_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

	# not a test: prints what long lists cost (see the file)
	add_executable(list_memory_bench tests/list_memory_bench.cpp)
	gamegui_warnings(list_memory_bench)
	target_include_directories(list_memory_bench PRIVATE src/guilib)
	target_link_libraries(list_memory_bench PRIVATE guilib)

	find_package(Threads REQUIRED)
	add_executable(resource_manager_test tests/resource_manager_test.cpp)
	gamegui_warnings(resource_manager_test)
	target_include_directories(resource_manager_test PRIVATE src/guilib)
	target_link_libraries(resource_manager_test PRIVATE Threads::Threads)
	add_test(NAME resource_manager_test COMMAND resource_manager_test)

	if(TARGET guidevtools)
		# real sockets on 127.0.0.1, port 0
		add_executable(devtools_transport_test tests/devtools_transport_test.cpp)
		gamegui_warnings(devtools_transport_test)
		target_include_directories(devtools_transport_test PRIVATE src/guilib)
		target_link_libraries(devtools_transport_test PRIVATE guidevtools Threads::Threads)
		if(WIN32)
			target_link_libraries(devtools_transport_test PRIVATE ws2_32)
		endif()
		add_test(NAME devtools_transport_test COMMAND devtools_transport_test)

		# the protocol through the in-process loopback (one test over sockets)
		add_executable(devtools_protocol_test tests/devtools_protocol_test.cpp)
		gamegui_warnings(devtools_protocol_test)
		target_include_directories(devtools_protocol_test PRIVATE src/guilib)
		# libpng reads the screenshots back: png.h from png_static, whose
		# code comes in through guidevtools (linked once, so ld names no
		# duplicate library)
		target_include_directories(devtools_protocol_test SYSTEM PRIVATE
			$<TARGET_PROPERTY:png_static,INTERFACE_INCLUDE_DIRECTORIES>)
		target_link_libraries(devtools_protocol_test PRIVATE guidevtools nlohmann_json::nlohmann_json Threads::Threads)
		if(WIN32)
			target_link_libraries(devtools_protocol_test PRIVATE ws2_32)
		endif()
		add_test(NAME devtools_protocol_test COMMAND devtools_protocol_test
			${CMAKE_CURRENT_SOURCE_DIR}/bin/data ${CMAKE_CURRENT_SOURCE_DIR}/tests/data)

		# the GameGUI domain through the loopback
		add_executable(devtools_gamegui_test tests/devtools_gamegui_test.cpp)
		gamegui_warnings(devtools_gamegui_test)
		target_include_directories(devtools_gamegui_test PRIVATE src/guilib)
		# libpng reads the screenshots back, as in devtools_protocol_test
		target_include_directories(devtools_gamegui_test SYSTEM PRIVATE
			$<TARGET_PROPERTY:png_static,INTERFACE_INCLUDE_DIRECTORIES>)
		target_link_libraries(devtools_gamegui_test PRIVATE guidevtools nlohmann_json::nlohmann_json)
		add_test(NAME devtools_gamegui_test COMMAND devtools_gamegui_test
			${CMAKE_CURRENT_SOURCE_DIR}/bin/data ${CMAKE_CURRENT_SOURCE_DIR}/tests/data)
	endif()

	if(GAMEGUI_RENDERER_SOFTWARE)
		add_executable(software_renderer_test tests/software_renderer_test.cpp)
		gamegui_warnings(software_renderer_test)
		target_link_libraries(software_renderer_test PRIVATE guiplatform_software)
		add_test(NAME software_renderer_test COMMAND software_renderer_test)

		add_executable(frame_damage_test tests/frame_damage_test.cpp)
		gamegui_warnings(frame_damage_test)
		target_include_directories(frame_damage_test PRIVATE src/guilib src)
		target_link_libraries(frame_damage_test PRIVATE guiplatform_software)
		add_test(NAME frame_damage_test COMMAND frame_damage_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

		add_executable(emoji_test tests/emoji_test.cpp)
		gamegui_warnings(emoji_test)
		target_include_directories(emoji_test PRIVATE src/guilib src)
		target_link_libraries(emoji_test PRIVATE guiplatform_software)
		add_test(NAME emoji_test COMMAND emoji_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)

		add_executable(international_test tests/international_test.cpp)
		gamegui_warnings(international_test)
		target_include_directories(international_test PRIVATE src/guilib src)
		target_link_libraries(international_test PRIVATE guiplatform_software)
		add_test(NAME international_test COMMAND international_test ${CMAKE_CURRENT_SOURCE_DIR}/bin/data)
	endif()
endif()
