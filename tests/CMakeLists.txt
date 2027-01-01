# The headless tests: one program per tests/<name>.cpp, run by ctest.
#
# gamegui_add_test(<name> [NO_TEST] [SOURCE <file>] [LIBS <targets>...] [ARGS <arguments>...])
#   builds tests/<name>.cpp with gamegui's warning set, links LIBS (default
#   gamegui::guilib) and registers it with ctest, which passes ARGS. NO_TEST
#   builds a program that is run by hand (a benchmark) and not by ctest.
#
# GAMEGUI_DATA is the sample's data (bin/data), GAMEGUI_TEST_DATA the tests'
# own files (tests/data).
set(GAMEGUI_DATA "${gamegui_SOURCE_DIR}/bin/data")
set(GAMEGUI_TEST_DATA "${CMAKE_CURRENT_SOURCE_DIR}/data")

function(gamegui_add_test name)
	cmake_parse_arguments(PARSE_ARGV 1 arg "NO_TEST" "SOURCE" "LIBS;ARGS")
	if(NOT arg_LIBS)
		set(arg_LIBS gamegui::guilib)
	endif()
	if(NOT arg_SOURCE)
		set(arg_SOURCE ${name}.cpp)
	endif()
	add_executable(${name} ${arg_SOURCE})
	gamegui_warnings(${name})
	# the tests reach guilib's internal headers as "src/..."
	target_include_directories(${name} PRIVATE "${gamegui_SOURCE_DIR}/src/guilib")
	target_link_libraries(${name} PRIVATE ${arg_LIBS})
	set_target_properties(${name} PROPERTIES FOLDER "Tests")
	if(NOT arg_NO_TEST)
		add_test(NAME ${name} COMMAND ${name} ${arg_ARGS})
	endif()
endfunction()

gamegui_add_test(script_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(script_compat_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(atlas_upload_test ARGS ${GAMEGUI_DATA})
if(TARGET guiplatform AND TARGET glfw)
	gamegui_add_test(opengl_upload_test LIBS gamegui::guiplatform glfw)
	add_test(NAME opengl_offscreen_upload_test COMMAND opengl_upload_test --offscreen)
	set_tests_properties(opengl_upload_test opengl_offscreen_upload_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()
if(TARGET guiplatform_metal)
	foreach(name IN ITEMS metal_upload_test metal_slots_test)
		gamegui_add_test(${name} SOURCE ${name}.mm LIBS gamegui::guiplatform_metal)
		target_compile_options(${name} PRIVATE -fobjc-arc)
		set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
	endforeach()
	add_test(NAME metal_texture_memory_test COMMAND metal_upload_test --batch 4 --bench-memory)
	set_tests_properties(metal_texture_memory_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()
if(TARGET guiplatform_vulkan)
	gamegui_add_test(vulkan_upload_test LIBS gamegui::guiplatform_vulkan)
	set_tests_properties(vulkan_upload_test PROPERTIES
		SKIP_RETURN_CODE 77 TIMEOUT 60 FAIL_REGULAR_EXPRESSION "Validation Error|SYNC-HAZARD")
	if(NOT MSVC)
		target_compile_options(vulkan_upload_test PRIVATE -Wno-missing-field-initializers)
	endif()
endif()
gamegui_add_test(clay_shim_test)
gamegui_add_test(layout_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(propertylist_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(controls_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(input_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(system_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(window_lifetime_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(transition_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(style_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(animator_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(render_props_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(property_table_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(states_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(draw_cache_test ARGS ${GAMEGUI_DATA})
gamegui_add_test(automation_test ARGS ${GAMEGUI_DATA} ${GAMEGUI_TEST_DATA})
gamegui_add_test(selector_test ARGS ${GAMEGUI_DATA} ${GAMEGUI_TEST_DATA})
gamegui_add_test(virtuallist_test ARGS ${GAMEGUI_DATA})

# timings, run by hand: tests/style_bench.cpp says how
gamegui_add_test(style_bench NO_TEST)
# prints what long lists cost (see the file)
gamegui_add_test(list_memory_bench NO_TEST)

# the texture cache alone: a header-only template, no guilib
find_package(Threads REQUIRED)
gamegui_add_test(resource_manager_test LIBS Threads::Threads)

if(TARGET guidevtools)
	set(devtools_libs gamegui::guidevtools Threads::Threads)
	if(WIN32)
		list(APPEND devtools_libs ws2_32)
	endif()

	# real sockets on 127.0.0.1, port 0
	gamegui_add_test(devtools_transport_test LIBS ${devtools_libs})

	# the protocol through the in-process loopback (one test over sockets)
	gamegui_add_test(devtools_protocol_test
		LIBS ${devtools_libs} nlohmann_json::nlohmann_json
		ARGS ${GAMEGUI_DATA} ${GAMEGUI_TEST_DATA})

	# the GameGUI domain through the loopback
	gamegui_add_test(devtools_gamegui_test
		LIBS gamegui::guidevtools nlohmann_json::nlohmann_json
		ARGS ${GAMEGUI_DATA} ${GAMEGUI_TEST_DATA})

	# libpng reads the screenshots back: png.h from png_static, whose code
	# comes in through guidevtools (linked once, so ld names no duplicate
	# library)
	foreach(name devtools_protocol_test devtools_gamegui_test)
		target_include_directories(${name} SYSTEM PRIVATE
			$<TARGET_PROPERTY:png_static,INTERFACE_INCLUDE_DIRECTORIES>)
	endforeach()
endif()

if(TARGET guitest_host AND TARGET guidevtools AND GAMEGUI_RENDERER_SOFTWARE)
	gamegui_add_test(sample_lifecycle_test
		LIBS guitest_host nlohmann_json::nlohmann_json Threads::Threads
		ARGS ${GAMEGUI_DATA})
	set_tests_properties(sample_lifecycle_test PROPERTIES TIMEOUT 60)
endif()

if(GAMEGUI_RENDERER_SOFTWARE)
	if(TARGET guitest)
		add_test(NAME glass_controls_test COMMAND guitest --headless --renderer software --no-vsync
			--data ${GAMEGUI_DATA} --scheme glass --script guitest/glass.script)
	endif()
	gamegui_add_test(software_upload_test LIBS gamegui::guiplatform_software)
	gamegui_add_test(software_renderer_test LIBS gamegui::guiplatform_software)
	# Intercept the actual pthread calls from libstdc++ in this test alone.
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT GAMEGUI_SANITIZERS)
		target_compile_definitions(software_renderer_test PRIVATE GAMEGUI_TEST_WORKER_FAILURE=1)
		target_link_options(software_renderer_test PRIVATE -static-libstdc++ "LINKER:--wrap=pthread_create" "LINKER:--wrap=pthread_join")
		set_tests_properties(software_renderer_test PROPERTIES TIMEOUT 120)
	endif()
	gamegui_add_test(frame_damage_test LIBS gamegui::guiplatform_software ARGS ${GAMEGUI_DATA})
	gamegui_add_test(emoji_test LIBS gamegui::guiplatform_software ARGS ${GAMEGUI_DATA})
	gamegui_add_test(international_test LIBS gamegui::guiplatform_software ARGS ${GAMEGUI_DATA})
endif()

# Every header compiles on its own: one translation unit per header, without
# guilib's precompiled header, which would hide a missing #include.
set(header_dirs "${gamegui_SOURCE_DIR}/src")
file(GLOB header_check_headers CONFIGURE_DEPENDS RELATIVE "${header_dirs}"
	"${header_dirs}/guilib/guilib.h"
	"${header_dirs}/guilib/src/*.h")
set(header_check_libs gamegui::guilib)
if(GAMEGUI_RENDERER_SOFTWARE)
	list(APPEND header_check_headers guiplatform/renderer_software.h)
	list(APPEND header_check_libs gamegui::guiplatform_software)
endif()
if(TARGET guidevtools)
	file(GLOB devtools_headers CONFIGURE_DEPENDS RELATIVE "${header_dirs}" "${header_dirs}/guidevtools/*.h")
	list(APPEND header_check_headers ${devtools_headers})
	list(APPEND header_check_libs gamegui::guidevtools nlohmann_json::nlohmann_json)
endif()
set(header_check_sources)
foreach(header ${header_check_headers})
	string(REGEX REPLACE "\\.h$" ".cpp" source "${CMAKE_CURRENT_BINARY_DIR}/header_check/${header}")
	file(CONFIGURE OUTPUT "${source}" CONTENT "#include <${header}>\n")
	list(APPEND header_check_sources "${source}")
endforeach()
add_library(gamegui_header_check OBJECT ${header_check_sources})
gamegui_warnings(gamegui_header_check)
target_link_libraries(gamegui_header_check PRIVATE ${header_check_libs})
set_target_properties(gamegui_header_check PROPERTIES FOLDER "Tests")
