# libpng needs ZLIB::ZLIB at link time and the headers for pnglibconf.h.
# Keep this imported target local to libpng so a host can find its own zlib.
if(NOT TARGET ZLIB::ZLIB)
	add_library(ZLIB::ZLIB INTERFACE IMPORTED)
	target_link_libraries(ZLIB::ZLIB INTERFACE ZLIB::ZLIBSTATIC)
	set(ZLIB_INCLUDE_DIRS "${zlib_SOURCE_DIR};${zlib_BINARY_DIR}")
endif()
set(ZLIB_FOUND TRUE)
