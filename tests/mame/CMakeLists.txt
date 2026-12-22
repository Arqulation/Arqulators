# Chips ported from MAME beside MAME's own, compiled from a MAME source tree that isn't in this repository:
# cmake -DARQULATORS_MAME=path/to/mame. They were ported from MAME 0.289 (commit
# f34f02505e32c1993c6a782b6814232cbfc74e36), and another version may play otherwise. emu.h and dirom.h here
# stand in for MAME's own. This folder is its own because it enables C++, which the tests above build
# without. (-fwrapv: MAME's sums may go past 32 bits on settings only a test makes, and wrap here.)
enable_language(CXX)

add_executable(msm6295lock ../msm6295lock.c okim6295.cpp)
target_link_libraries(msm6295lock arqulators-msm6295)
add_test(NAME msm6295-mame COMMAND msm6295lock 1 20000000)

add_executable(qsoundlock ../qsoundlock.c qsoundhle.cpp)
target_link_libraries(qsoundlock arqulators-qsound)
add_test(NAME qsound-mame COMMAND qsoundlock 1 5000000)

foreach(form msm6295lock qsoundlock)
	set_target_properties(${form} PROPERTIES C_STANDARD 11 CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
	target_include_directories(${form} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${ARQULATORS_MAME}/src/devices)
	target_compile_options(${form} PRIVATE -O2 -Wno-unused-function $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra>
		$<$<COMPILE_LANGUAGE:CXX>:-fwrapv -fno-lifetime-dse -Wno-unused-value>)
endforeach()
