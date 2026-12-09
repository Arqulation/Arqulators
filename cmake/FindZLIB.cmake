# find_package(ZLIB) for libchdr: the ZLIB::ZLIB Arqulators already has (the system's, or the static one
# from deps/zlib), so a build without a system zlib finds it too; CMake's own search otherwise.
if(TARGET ZLIB::ZLIB)
	set(ZLIB_FOUND TRUE)
	return()
endif()
include(${CMAKE_ROOT}/Modules/FindZLIB.cmake)
