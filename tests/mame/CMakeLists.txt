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

# (the processor's class is cut out of MAME's source, so that nothing else of MAME's is needed)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_command(OUTPUT mamecore.hpp
	COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/upd7810wrap.py ${ARQULATORS_MAME} ${CMAKE_CURRENT_BINARY_DIR}/mamecore.hpp
	DEPENDS upd7810wrap.py)
add_executable(upd7810lock ../upd7810lock.cpp ../upd7810ours.c ${CMAKE_CURRENT_BINARY_DIR}/mamecore.hpp)
target_include_directories(upd7810lock PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ..)
target_link_libraries(upd7810lock arqulators-upd7810)
add_test(NAME upd7810-mame COMMAND upd7810lock 1 5000000)

# MAME's objects count on memory that was cleared before their constructors ran. Only GCC takes such a clearing out, and only it knows the
# option that keeps it.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	set(OLD_OBJECTS -fno-lifetime-dse)
endif()

foreach(form msm6295lock qsoundlock upd7810lock)
	set_target_properties(${form} PROPERTIES C_STANDARD 11 CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
	target_include_directories(${form} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${ARQULATORS_MAME}/src/devices)
	target_compile_options(${form} PRIVATE -O2 -Wno-unused-function $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra>
		$<$<COMPILE_LANGUAGE:CXX>:-fwrapv ${OLD_OBJECTS} -Wno-unused-value>)
endforeach()

# (this one has an emu.h of its own; -O1, as MAME's instructions are one file of 36,000 lines)
add_executable(m68020lock ../m68020lock.c m68020/m68020.cpp m68020/stubs.cpp)
set_target_properties(m68020lock PROPERTIES C_STANDARD 11 CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(m68020lock PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/m68020 ${CMAKE_CURRENT_SOURCE_DIR}/.. ${ARQULATORS_MAME}/src/devices ${ARQULATORS_MAME}/3rdparty)
target_compile_options(m68020lock PRIVATE -O1 -Wno-unused-function $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra> $<$<COMPILE_LANGUAGE:CXX>:-w -fwrapv ${OLD_OBJECTS}>)
target_link_libraries(m68020lock arqulators-m68020)
add_test(NAME m68020-mame COMMAND m68020lock 1 20)
add_test(NAME m68020-mame-traced COMMAND ${CMAKE_COMMAND} -E env TRACE=1 $<TARGET_FILE:m68020lock> 2 20)
add_test(NAME m68020-mame-programs COMMAND ${CMAKE_COMMAND} -E env PROGRAMS=4000 $<TARGET_FILE:m68020lock> 3 400)

# NEC's V20, V30 and V33, and the V25 and V35 (an emu.h of their own too): one of ours to a program, as nec.inc makes one to a file
add_library(mamenec STATIC nec/nec.cpp nec/v25.cpp nec/v25sfr.cpp)
set_target_properties(mamenec PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(mamenec PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/nec ${CMAKE_CURRENT_SOURCE_DIR}/.. ${ARQULATORS_MAME}/src/devices ${ARQULATORS_MAME}/src/emu ${ARQULATORS_MAME}/src/lib/util)
target_compile_options(mamenec PRIVATE -O1 -w -fwrapv ${OLD_OBJECTS})
foreach(kind 20 25 30 33 35)
	add_executable(neclock${kind} ../neclock.c)
	set_target_properties(neclock${kind} PROPERTIES C_STANDARD 11 LINKER_LANGUAGE CXX)
	target_compile_definitions(neclock${kind} PRIVATE NEC_KIND=${kind})
	target_compile_options(neclock${kind} PRIVATE -O2 -Wall -Wextra -Wno-unused-function)
	target_link_libraries(neclock${kind} arqulators-nec mamenec)
	add_test(NAME nec-mame-v${kind} COMMAND neclock${kind} 1 1000000)
endforeach()
