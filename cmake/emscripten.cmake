# A libretro core for the web: the core and what it links, merged into one static archive that a page's
# own Emscripten link (emcc ... name.a) takes in place of a .so. The libretro buildbot's name for it is
# <core>_libretro_emscripten.a, and RetroArch's web build links the same file.
#
#   include(arqulators/cmake/emscripten.cmake)
#   arqulators_emscripten_bundle(arq_nes_libretro_emscripten arq_nes_libretro_core arq_nes arqulators-libretro ...)
#
# <name> is the archive's name (written as <name>.a in the build directory), the rest the STATIC targets
# that go in it, the one holding retro_* first. List zlib's target too (configure with
# -DARQULATORS_STATIC_ZLIB=ON, which builds deps/zlib) and the archive needs nothing from a sysroot port.
function(arqulators_emscripten_bundle name)
	set(out ${CMAKE_BINARY_DIR}/${name}.a)
	set(script "create ${out}\n")
	set(deps "")
	foreach(target IN LISTS ARGN)
		string(APPEND script "addlib $<TARGET_FILE:${target}>\n")
		list(APPEND deps ${target})
	endforeach()
	string(APPEND script "save\nend\n")
	file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/${name}.mri CONTENT "${script}")
	# emar is llvm-ar: it reads an MRI script on stdin, and a core's .a files keep every member
	add_custom_command(OUTPUT ${out} COMMAND ${CMAKE_AR} -M < ${CMAKE_BINARY_DIR}/${name}.mri
		DEPENDS ${deps} ${CMAKE_BINARY_DIR}/${name}.mri COMMENT "Bundling ${name}.a")
	add_custom_target(${name} DEPENDS ${out})
endfunction()
