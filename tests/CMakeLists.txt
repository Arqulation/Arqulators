# arqulators_spirv() compiles the shaders as spirv-test builds, and spirv-test checks their SPIR-V
# when it runs.
add_executable(spirv-test spirv/spirv-test.c)
set_target_properties(spirv-test PROPERTIES C_STANDARD 11)
target_compile_options(spirv-test PRIVATE -Wall -Wextra)
arqulators_spirv(spirv-test spirv/blit.vert spirv/blit.frag)
arqulators_spirv(spirv-test spirv/fill.comp DEFINES WIDTH=8 HEIGHT=4)
arqulators_spirv(spirv-test spirv/fill.comp PREFIX wide_ DEFINES WIDTH=64 HEIGHT=1 VULKAN 1.1)
add_test(NAME spirv COMMAND spirv-test)

# A shader that doesn't compile. arqulators-spirv has to name its file and line, even after a -D.
arqulators_spirv_tool(tool toolDepends)
add_test(NAME spirv-error COMMAND ${tool} -D UNUSED=1 ${CMAKE_CURRENT_SOURCE_DIR}/spirv/broken.frag
	${CMAKE_CURRENT_BINARY_DIR}/broken.frag.h broken_frag)
set_tests_properties(spirv-error PROPERTIES PASS_REGULAR_EXPRESSION "broken\\.frag:6: error: 'undeclared' : undeclared identifier")
# The same for an include it can't find.
add_test(NAME spirv-missing-include COMMAND ${tool} ${CMAKE_CURRENT_SOURCE_DIR}/spirv/missing.frag
	${CMAKE_CURRENT_BINARY_DIR}/missing.frag.h missing_frag)
set_tests_properties(spirv-missing-include PROPERTIES PASS_REGULAR_EXPRESSION "missing\\.frag:3: error:.*nowhere\\.glsl")

# Copying what the old arm names left (libretro/migrate.c), in a home folder made for it.
add_executable(migrate-test migrate.c)
set_target_properties(migrate-test PROPERTIES C_STANDARD 11)
target_compile_options(migrate-test PRIVATE -Wall -Wextra)
target_link_libraries(migrate-test arqulators-libretro)
add_test(NAME migrate COMMAND migrate-test)

# The options a core reads, kept until the frontend changes one (tests/optionstest.c).
add_executable(optionstest optionstest.c)
set_target_properties(optionstest PROPERTIES C_STANDARD 11)
target_compile_options(optionstest PRIVATE -Wall -Wextra)
target_link_libraries(optionstest arqulators-libretro)
add_test(NAME options COMMAND optionstest)

# The 68000 (cpu/m68k) run for a million instructions on random memory: its registers at the end and the
# hash of every read, write and clock on the way. It is built both ways and must give the one result: with
# its instructions all inlined into one function (which takes the compiler about 1.2 GB at -O1 and more
# above it), and with M68K_SPLIT, each case a function of its own (about 0.6 GB).
set(M68K_RESULT
	"1000000 pc=022c9b8a sr=2300 sp=5a88dfb6 irc=de6f ir=431f stop=0 d0=84004594 d1=0000006a d2=b4679512 d3=05a5f474 d4=002e69ff d5=43b9e595 d6=7efcd961 d7=3e715c46 a0=11a75932 a1=5a888446 a2=9dfc5fe2 a3=5a88c9cf a4=00000e66 a5=59bcf809 a6=054000cd a7=0610d0a4 clock=25172964 hash=250f25f1babb621f")
foreach(form m68kfuzz m68kfuzz-split)
	add_executable(${form} m68kfuzz.c)
	set_target_properties(${form} PROPERTIES C_STANDARD 11)
	target_compile_options(${form} PRIVATE -Wall -Wextra -O1)
	target_link_libraries(${form} arqulators-m68k)
endforeach()
target_compile_definitions(m68kfuzz-split PRIVATE M68K_SPLIT)
add_test(NAME m68k COMMAND m68kfuzz 1 1000000)
add_test(NAME m68k-split COMMAND m68kfuzz-split 1 1000000)
set_tests_properties(m68k m68k-split PROPERTIES PASS_REGULAR_EXPRESSION "${M68K_RESULT}")

# The Z80 (cpu/z80) the same way, for a million instructions with interrupts among them. arqGEN's copy
# (which it compares with ares's Z80) waits out a HALT a T state at a time with R still; this one runs
# NOPs there, as Zilog's manual has it, so its clock and R differ and the rest is the same: arqGEN's
# result was ir=006f clock=4813628 hash=fc85d550cfe721bc. The test doesn't reset it (z80Reset), so that
# goes unused. An NMI's push comes after its 5 T state M1 cycle, as the manual has it (arqGEN's before
# it): the registers and the clock are the same, the accesses' times differ (the hash was
# 0b37738ed8e6d731).
add_executable(z80fuzz z80fuzz.c)
set_target_properties(z80fuzz PROPERTIES C_STANDARD 11)
target_compile_options(z80fuzz PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(z80fuzz arqulators-z80)
add_test(NAME z80 COMMAND z80fuzz 1 1000000)
set_tests_properties(z80 PROPERTIES PASS_REGULAR_EXPRESSION
	"1000000 pc=0076 sp=bbc8 af=9082 bc=3d49 de=4aa3 hl=d34b ix=ce16 iy=3980 ir=004e wz=0066 af'=4a00 bc'=ab83 de'=8167 hl'=8282 ei=0 p=0 q=0 halt=0 iff=00 im=0 clock=5756633 hash=964f842689174a0d")

# The Z80's T states and its interrupts' rules, from Zilog's manual (tests/z80test.c).
add_executable(z80test z80test.c)
set_target_properties(z80test PROPERTIES C_STANDARD 11)
target_compile_options(z80test PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(z80test arqulators-z80)
add_test(NAME z80-manual COMMAND z80test)

# The address the Z80 has on the bus in each cycle, its internal ones too (tests/z80bus.c).
add_executable(z80bus z80bus.c)
set_target_properties(z80bus PROPERTIES C_STANDARD 11)
target_compile_options(z80bus PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(z80bus arqulators-z80)
add_test(NAME z80-bus COMMAND z80bus)

# The MCS-48's cycles, instructions, stack, interrupts and timer, from Intel's manual (tests/mcs48test.c).
add_executable(mcs48test mcs48test.c)
set_target_properties(mcs48test PROPERTIES C_STANDARD 11)
target_compile_options(mcs48test PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(mcs48test arqulators-mcs48)
add_test(NAME mcs48-manual COMMAND mcs48test)

# The V810 against NEC's manual, its bit strings against a plain way and its floating point against wider arithmetic
# (tests/v810test.c).
add_executable(v810test v810test.c)
set_target_properties(v810test PROPERTIES C_STANDARD 11)
target_compile_options(v810test PRIVATE -Wall -Wextra -Wno-unused-function -O2)
target_link_libraries(v810test arqulators-v810 m)
add_test(NAME v810-manual COMMAND v810test)

# The V810's recompiler against its instructions, by random programs in a small machine (tests/v810jittest.c).
add_executable(v810jittest v810jittest.c)
set_target_properties(v810jittest PROPERTIES C_STANDARD 11)
target_compile_options(v810jittest PRIVATE -Wall -Wextra -Wno-unused-function -O2)
target_link_libraries(v810jittest arqulators-v810)
add_test(NAME v810-recompiler COMMAND v810jittest)

# The R800 against a turbo R's own times (tests/r800test.c).
add_executable(r800test r800test.c)
set_target_properties(r800test PROPERTIES C_STANDARD 11)
target_compile_options(r800test PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(r800test arqulators-z80)
add_test(NAME r800 COMMAND r800test)

# ZEXALL, the instruction exerciser whose CRCs come from a real Z80 (tests/z80zexall.c), given MAME's
# zexall set: cmake -DARQULATORS_ZEXALL=path/to/zexall.zip. It runs 46.7 billion clocks, about a
# minute.
add_executable(z80zexall z80zexall.c)
set_target_properties(z80zexall PROPERTIES C_STANDARD 11)
target_compile_options(z80zexall PRIVATE -Wall -Wextra -Wno-unused-function -O2)
target_include_directories(z80zexall PRIVATE ${PROJECT_SOURCE_DIR}/deps/libchdr/deps/miniz-3.1.1)
target_link_libraries(z80zexall arqulators-z80 miniz)
set(ARQULATORS_ZEXALL "" CACHE FILEPATH "MAME's zexall set (zexall.zip), for the z80-zexall test")
if(ARQULATORS_ZEXALL)
	add_test(NAME z80-zexall COMMAND z80zexall ${ARQULATORS_ZEXALL})
	set_tests_properties(z80-zexall PROPERTIES TIMEOUT 7200)
endif()

# The V30MZ (cpu/v30) the same way, for a million instructions on 1 MiB of random memory with buses of
# both widths and speeds (tests/v30bus.h), interrupts and NMIs among them. ares's V30MZ, which this one
# is ported from, built out of tree in the same machine, gave the same line for this and seven other
# seeds, until the core took the chip's flags and NEC's clocks where they differ from ares's (v30.inc).
add_executable(v30fuzz v30fuzz.c)
set_target_properties(v30fuzz PROPERTIES C_STANDARD 11)
target_compile_options(v30fuzz PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(v30fuzz arqulators-v30)
add_test(NAME v30 COMMAND v30fuzz 1 1000000)
set_tests_properties(v30 PROPERTIES PASS_REGULAR_EXPRESSION
	"1000000 aw=3600 cw=add5 dw=289a bw=e8a9 sp=c07f bp=d2cd ix=3c7a iy=d14d ds1=b33b ps=201b ss=3b28 ds0=87dc pc=4402 pfp=4402 psw=f446 halt=0 clock=5706942 hash=2034fab53bbfeb4f")

# The TLCS-900/H (cpu/tlcs900) the same way, for a million instructions on 1 MiB of random memory seen all
# over the 24-bit address space, with buses of both widths and four speeds (tests/tlcs900bus.h),
# interrupts, micro DMA with random registers, and forms random memory seldom holds among them; they reach
# all of tlcs900.inc but its save-state sanitizer and one unreachable default. ares's TLCS-900/H, which
# this one is ported from, built out of tree in the same machine, gave the same line for this and seven
# other seeds, on x86-64 and on AArch64. The core now follows Toshiba where ares differs from its plain
# text (tlcs900.inc, "Not ares's"); tlcs900fuzz-ares, built with TLCS_ARES, is ares's way and keeps ares's
# line.
add_executable(tlcs900fuzz tlcs900fuzz.c)
set_target_properties(tlcs900fuzz PROPERTIES C_STANDARD 11)
target_compile_options(tlcs900fuzz PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(tlcs900fuzz arqulators-tlcs900)
add_test(NAME tlcs900 COMMAND tlcs900fuzz 1 1000000)
set_tests_properties(tlcs900 PROPERTIES PASS_REGULAR_EXPRESSION
	"1000000 pc=0000a8e9 sr=8900 fp=01 xwa=e75ce309 xbc=00000078 xde=60e91301 xhl=00001ad9 xix=03812867 xiy=5180724e xiz=2b046293 xsp=ffffffec intnest=afb2 halt=0 pic=2 regs=aaba04d935121fa3 clock=230565166 hash=23f5af63ec5a543a")
add_executable(tlcs900fuzz-ares tlcs900fuzz.c)
set_target_properties(tlcs900fuzz-ares PROPERTIES C_STANDARD 11)
target_compile_options(tlcs900fuzz-ares PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_compile_definitions(tlcs900fuzz-ares PRIVATE TLCS_ARES)
target_link_libraries(tlcs900fuzz-ares arqulators-tlcs900)
add_test(NAME tlcs900-ares COMMAND tlcs900fuzz-ares 1 1000000)
set_tests_properties(tlcs900-ares PROPERTIES PASS_REGULAR_EXPRESSION
	"1000000 pc=47478147 sr=8883 fp=11 xwa=d93cdcb5 xbc=c2c807bf xde=57f9a855 xhl=747e2437 xix=487a0001 xiy=00f5c881 xiz=77c2f884 xsp=ffffffa0 intnest=2c1f halt=0 pic=0 regs=32b786473fe113af clock=1437397332 hash=78ee324da13094b9")

# The TLCS-900/H's clocks and flags against Toshiba's manual (tests/tlcs900test.c), where they differ known
# and listed in arqPCKT's docs/OPEN.md.
add_executable(tlcs900test tlcs900test.c)
set_target_properties(tlcs900test PROPERTIES C_STANDARD 11)
target_compile_options(tlcs900test PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(tlcs900test arqulators-tlcs900)
add_test(NAME tlcs900-manual COMMAND tlcs900test)
add_executable(tlcs900test-ares tlcs900test.c)
set_target_properties(tlcs900test-ares PROPERTIES C_STANDARD 11)
target_compile_options(tlcs900test-ares PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_compile_definitions(tlcs900test-ares PRIVATE TLCS_ARES)
target_link_libraries(tlcs900test-ares arqulators-tlcs900)
add_test(NAME tlcs900-manual-ares COMMAND tlcs900test-ares)

# The V30MZ's clocks against NEC's manual (the repeats' against FluBBa's WSTimingTest too), its interrupts'
# rules against the WSdev wiki's V30MZ pages, and the flags the manual leaves undefined as FluBBa's
# WSCpuTest finds them on the chip (tests/v30test.c).
add_executable(v30test v30test.c)
set_target_properties(v30test PROPERTIES C_STANDARD 11)
target_compile_options(v30test PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(v30test arqulators-v30)
add_test(NAME v30-manual COMMAND v30test)

# The OPN (snd/opn) given random register writes between samples for a million samples: as a YM2612, what
# arqGEN's copy gave, which it compares with ares's YM2612; as a YM3438 and as the YM2610's four FM
# channels, what this one gave when each was made.
foreach(form opnfuzz opnfuzz-ym3438 opnfuzz-opnb)
	add_executable(${form} opnfuzz.c)
	set_target_properties(${form} PROPERTIES C_STANDARD 11)
	target_compile_options(${form} PRIVATE -Wall -Wextra -O1)
	target_link_libraries(${form} arqulators-opn m)
endforeach()
target_compile_definitions(opnfuzz-ym3438 PRIVATE OPN_YM3438=1)
add_test(NAME opn COMMAND opnfuzz 1 1000000)
set_tests_properties(opn PROPERTIES PASS_REGULAR_EXPRESSION "1000000 512 512 9e63a7a958f97d46")
add_test(NAME opn-ym3438 COMMAND opnfuzz-ym3438 1 1000000)
set_tests_properties(opn-ym3438 PROPERTIES PASS_REGULAR_EXPRESSION "1000000 0 -32 d729f8a58f789a66")
target_compile_definitions(opnfuzz-opnb PRIVATE OPN_OPNB=1 OPN_CHANNELS=0x36 OPN_DAC=0)
add_test(NAME opn-opnb COMMAND opnfuzz-opnb 1 1000000)

# AArch64's operations as x86-64 code (emit/x64a64.h), each held against what AArch64 has it do.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
	add_executable(x64a64test x64a64test.c)
	set_target_properties(x64a64test PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
	target_compile_options(x64a64test PRIVATE -Wall -Wextra -O1)
	add_test(NAME x64a64 COMMAND x64a64test)
endif()
set_tests_properties(opn-opnb PROPERTIES PASS_REGULAR_EXPRESSION "1000000 0 0 5bc0d547fe4617ab")

# The OPLL (snd/opll) as a YM2413 and as the VRC7's: against the YM2413 Application Manual's tables and
# what was measured on a YM2413 (tests/oplltest.c), then given random register writes between samples for a
# million samples, what each gave when it was made (tests/opllfuzz.c).
add_executable(oplltest oplltest.c)
add_executable(opllfuzz opllfuzz.c)
add_executable(opllfuzz-vrc7 opllfuzz.c)
target_compile_definitions(opllfuzz-vrc7 PRIVATE OPLL_VRC7=1)
foreach(form oplltest opllfuzz opllfuzz-vrc7)
	set_target_properties(${form} PROPERTIES C_STANDARD 11)
	target_compile_options(${form} PRIVATE -Wall -Wextra -Wno-unused-function -O1)
	target_link_libraries(${form} arqulators-opll m)
endforeach()
add_test(NAME opll-manual COMMAND oplltest)

# The OPL (snd/opl) as a Y8950 against its Application Manual (tests/opltest.c).
add_executable(opltest opltest.c)
set_target_properties(opltest PROPERTIES C_STANDARD 11)
target_compile_options(opltest PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(opltest arqulators-opl m)
add_test(NAME opl-manual COMMAND opltest)

# The YM2608 (snd/opna) as a program uses it (tests/opnatest.c)
add_executable(opnatest opnatest.c)
target_link_libraries(opnatest arqulators-opna)
add_test(NAME opna COMMAND opnatest)

# The OPL4 (snd/opl4) against its Application Manual (tests/opl4test.c).
add_executable(opl4test opl4test.c)
target_link_libraries(opl4test arqulators-opl4)
add_test(NAME opl4-manual COMMAND opl4test)

# The General MIDI synthesizer (snd/gm) with a font made in the test (tests/gmtest.c).
add_executable(gmtest gmtest.c)
target_link_libraries(gmtest arqulators-gm)
add_test(NAME gm COMMAND gmtest)

# The MT-32 (snd/mt32) with ROMs made in the test (tests/mt32test.c); it takes real ones too.
add_executable(mt32test mt32test.c)
target_link_libraries(mt32test arqulators-mt32)
add_test(NAME mt32 COMMAND mt32test)

add_test(NAME opll COMMAND opllfuzz 1 1000000)
set_tests_properties(opll PROPERTIES PASS_REGULAR_EXPRESSION "1000000 140 afebf9d96d1b7a8d")
add_test(NAME opll-vrc7 COMMAND opllfuzz-vrc7 1 1000000)
set_tests_properties(opll-vrc7 PROPERTIES PASS_REGULAR_EXPRESSION "1000000 284 999eebcabee8ee89")

# The OPM (snd/opm): against the YM2151 Application Manual's rules, and run in blocks against a few clocks at a
# time (tests/opmtest.c), then given random register writes at random clocks for a million samples, what it
# gave when it was made (tests/opmfuzz.c), the same on x86-64 and on AArch64.
add_executable(opmtest opmtest.c)
add_executable(opmfuzz opmfuzz.c)
foreach(form opmtest opmfuzz)
	set_target_properties(${form} PROPERTIES C_STANDARD 11)
	target_compile_options(${form} PRIVATE -Wall -Wextra -Wno-unused-function -O1)
	target_link_libraries(${form} arqulators-opm m)
endforeach()
add_test(NAME opm-manual COMMAND opmtest)
add_test(NAME opm COMMAND opmfuzz 1 1000000)
set_tests_properties(opm PROPERTIES PASS_REGULAR_EXPRESSION "1000002 9 e4f640a470259135")

# The OPM beside ymfm's YM2151, which it is ported from, bit for bit (tests/opmlockstep.c), given ymfm's
# folder: cmake -DARQULATORS_YMFM=path/to/ymfm. Eight million samples take about ten seconds.
set(ARQULATORS_YMFM "" CACHE PATH "Aaron Giles' ymfm, for the opm-ymfm test")
if(ARQULATORS_YMFM)
	enable_language(CXX)
	add_executable(opmlockstep opmlockstep.c opmymfm.cpp ${ARQULATORS_YMFM}/src/ymfm_opm.cpp)
	set_target_properties(opmlockstep PROPERTIES C_STANDARD 11 CXX_STANDARD 14)
	target_compile_options(opmlockstep PRIVATE -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -O2)
	target_include_directories(opmlockstep PRIVATE ${ARQULATORS_YMFM}/src)
	target_link_libraries(opmlockstep arqulators-opm)
	add_test(NAME opm-ymfm COMMAND opmlockstep 1 8000000)

	# And the YM2608's drums and samples, in the same way
	add_executable(opnalockstep opnalockstep.cpp ${ARQULATORS_YMFM}/src/ymfm_opn.cpp ${ARQULATORS_YMFM}/src/ymfm_adpcm.cpp ${ARQULATORS_YMFM}/src/ymfm_ssg.cpp)
	set_target_properties(opnalockstep PROPERTIES CXX_STANDARD 14)
	target_compile_options(opnalockstep PRIVATE -Wall -Wno-unused-parameter -O2)
	target_include_directories(opnalockstep PRIVATE ${ARQULATORS_YMFM}/src)
	target_link_libraries(opnalockstep arqulators-opna)
	add_test(NAME opna-ymfm COMMAND opnalockstep 1 3000000)
endif()

# Konami's SCC (snd/scc): run in stretches against a clock at a time
# The TMS9918's dots drawn together, against its steps, on random screens (tests/tms9918test.c)
add_executable(tms9918test tms9918test.c)
target_link_libraries(tms9918test arqulators-tms9918)
add_test(NAME tms9918 COMMAND tms9918test 1 400)

add_executable(scctest scctest.c)
target_link_libraries(scctest arqulators-scc)
add_test(NAME scc COMMAND scctest 1 20000)

# The 6522 VIA (io/m6522): its timers' times, runs of cycles at once against one at a time, and save states
# (tests/m6522test.c).
add_executable(m6522test m6522test.c)
set_target_properties(m6522test PROPERTIES C_STANDARD 11)
target_compile_options(m6522test PRIVATE -Wall -Wextra -O1)
target_link_libraries(m6522test arqulators-m6522)
# (Several seeds: a state that only some of them come to was missed with one)
foreach(seed RANGE 1 8)
	add_test(NAME m6522-${seed} COMMAND m6522test ${seed} 50000)
endforeach()

# The ARM CPU as an ARM60 (ARM_V3, with a FIQ line): multiply cycles, FIQs, and what it hasn't got.
add_executable(armv3test armv3test.c)
set_target_properties(armv3test PROPERTIES C_STANDARD 11)
target_compile_options(armv3test PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(armv3test arqulators-arm)
add_test(NAME armv3 COMMAND armv3test)

# The same CPU's block loads with the base in the list, as ARMv4T and as ARMv5TE (tests/armblocktest.c).
foreach(v5te 0 1)
	add_executable(armblocktest-v5te${v5te} armblocktest.c)
	set_target_properties(armblocktest-v5te${v5te} PROPERTIES C_STANDARD 11)
	target_compile_options(armblocktest-v5te${v5te} PRIVATE -Wall -Wextra -Wno-unused-function -O1)
	target_compile_definitions(armblocktest-v5te${v5te} PRIVATE ARM_V5TE=${v5te})
	target_link_libraries(armblocktest-v5te${v5te} arqulators-arm)
	add_test(NAME armblock-v5te${v5te} COMMAND armblocktest-v5te${v5te})
endforeach()

# The AY-3-8910 (snd/ay8910) and AY-3-8914: Skip, which takes steps in runs, against Step taking them one at
# a time, for a million runs between random register writes (tests/ayskip.c).
foreach(form ayskip ayskip-8914)
	add_executable(${form} ayskip.c)
	set_target_properties(${form} PROPERTIES C_STANDARD 11)
	target_compile_options(${form} PRIVATE -Wall -Wextra -Wno-unused-function -O1)
	target_link_libraries(${form} arqulators-ay8910)
endforeach()
target_compile_definitions(ayskip-8914 PRIVATE AY8910_8914=1)
add_test(NAME ay8910-skip COMMAND ayskip 1 1000000)
add_test(NAME ay8914-skip COMMAND ayskip-8914 1 1000000)

# The SP0256 and SPB640 on microcode the test writes, and given the SP0256-012's ROM (its 2 KiB, the
# Intellivoice's) every entry point's length and sound: cmake -DARQULATORS_SP0256_012=path/to/rom
# (tests/sp0256test.c). sp0256test-wide is the chip alone, without the SPB640, with the 14-bit output.
foreach(form sp0256test sp0256test-wide)
	add_executable(${form} sp0256test.c)
	set_target_properties(${form} PROPERTIES C_STANDARD 11)
	target_compile_options(${form} PRIVATE -Wall -Wextra -Wno-unused-function -O2)
	target_link_libraries(${form} arqulators-sp0256 arqulators-common)
endforeach()
target_compile_definitions(sp0256test-wide PRIVATE SP0256_SPB640=0 SP0256_WIDE=1)
set(ARQULATORS_SP0256_012 "" CACHE FILEPATH "The SP0256-012's 2 KiB ROM, for the sp0256 tests")
add_test(NAME sp0256 COMMAND sp0256test ${ARQULATORS_SP0256_012})
add_test(NAME sp0256-wide COMMAND sp0256test-wide ${ARQULATORS_SP0256_012})

# The ADSP-2105 and 2181 (cpu/adsp21xx): by hand, and random programs with their waits skipped and run (tests/adsp21test.c).
add_executable(adsp21test adsp21test.c)
set_target_properties(adsp21test PROPERTIES C_STANDARD 11)
target_compile_options(adsp21test PRIVATE -Wall -Wextra -O2)
target_link_libraries(adsp21test arqulators-adsp21xx)
add_test(NAME adsp21 COMMAND adsp21test)

# The MSM6295 (snd/msm6295) on a made-up sample ROM (tests/msm6295play.h): by hand, then given random
# commands for a million samples, in runs and one at a time, what it gave when it was made, which was the
# same as MAME's (tests/msm6295test.c).
add_executable(msm6295test msm6295test.c)
set_target_properties(msm6295test PROPERTIES C_STANDARD 11)
target_compile_options(msm6295test PRIVATE -Wall -Wextra -Wno-unused-function -O2)
target_link_libraries(msm6295test arqulators-msm6295 m)
add_test(NAME msm6295 COMMAND msm6295test 1 1000000)
set_tests_properties(msm6295 PROPERTIES PASS_REGULAR_EXPRESSION "^0 failures, 1000000 samples, hash d60618e3b8d9b33f")

# QSound (snd/qsound) on a made-up sample ROM and DSP program ROM (tests/qsoundplay.h): by hand, then given
# registers as a sound program writes them for a million samples and any values at all for a million more, in
# runs and one at a time, what it gave when it was made, which was the same as MAME's (tests/qsoundtest.c).
add_executable(qsoundtest qsoundtest.c)
set_target_properties(qsoundtest PROPERTIES C_STANDARD 11)
target_compile_options(qsoundtest PRIVATE -Wall -Wextra -Wno-unused-function -O2)
target_link_libraries(qsoundtest arqulators-qsound)
add_test(NAME qsound COMMAND qsoundtest 1 1000000)
set_tests_properties(qsound PROPERTIES PASS_REGULAR_EXPRESSION
	"^plain: 0 failures, 1000000 samples, hash 2acf2202f1687a9b\nwild: 0 failures, 1000000 samples, hash f9eda1bf9b3f4b81")

# The chips ported from MAME in lockstep with MAME's own, given its source: cmake
# -DARQULATORS_MAME=path/to/mame.
set(ARQULATORS_MAME "" CACHE PATH "A MAME source tree (0.289), for the lockstep tests of the chips ported from it")
if(ARQULATORS_MAME)
	add_subdirectory(mame)
endif()

# Save states from elsewhere (a file, a netplay host): the AY-3-8910, SN76489, TMS9918, OPN, OPLL, OPM, MSM6295,
# QSound and SP0256 given random states, each brought into range by its Loaded, which must change nothing in a state the chip saved
# itself (tests/chipstatefuzz.c). Built with -fsanitize=address,undefined in CMAKE_C_FLAGS it also stops
# at a read past a table or a shift out of range.
add_executable(chipstatefuzz chipstatefuzz.c)
set_target_properties(chipstatefuzz PROPERTIES C_STANDARD 11)
target_compile_options(chipstatefuzz PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(chipstatefuzz arqulators-ay8910 arqulators-sn76489 arqulators-tms9918 arqulators-opn arqulators-opll arqulators-opm
	arqulators-msm6295 arqulators-qsound arqulators-sp0256 m)
add_test(NAME chip-states COMMAND chipstatefuzz 1 200)

# Save states from elsewhere for arqGB (a file, a netplay host), on cartridges the test makes for each
# mapper: a state the console saved loads and saves again the same, one for another cartridge is
# refused (another model's is taken, outside the boot ROM), and damaged ones are brought into range by
# gbLoadState and run (tests/gbstatefuzz.c), with the interpreter and the recompiler. Built with
# -fsanitize=address,undefined in CMAKE_C_FLAGS it also stops at an index past an array, a shift out of
# range or a bool that is neither.
add_executable(gbstatefuzz gbstatefuzz.c)
set_target_properties(gbstatefuzz PROPERTIES C_STANDARD 11)
target_compile_options(gbstatefuzz PRIVATE -Wall -Wextra -O1)
target_link_libraries(gbstatefuzz arqulators-gb)
add_test(NAME gb-states COMMAND gbstatefuzz 1 1000)
add_test(NAME gb-states-jit COMMAND gbstatefuzz 1 1000 jit)

# Two of the Game Boy's recompiler, block interpreter and interpreter side by side on a game
# (tests/gbcorecmp.c); run by hand, there being no game here to run it on.
add_executable(gbcorecmp gbcorecmp.c)
set_target_properties(gbcorecmp PROPERTIES C_STANDARD 11)
target_compile_options(gbcorecmp PRIVATE -Wall -Wextra -O2)
target_link_libraries(gbcorecmp arqulators-gb)

# The V25 (cpu/nec) beside the V30MZ (cpu/v30), another author's, on the instructions both have: a million random
# ones from random registers and memory (tests/necfuzz.c).
add_executable(necfuzz necfuzz.c)
set_target_properties(necfuzz PROPERTIES C_STANDARD 11)
target_compile_options(necfuzz PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_link_libraries(necfuzz arqulators-nec arqulators-v30)
add_test(NAME nec-v30 COMMAND necfuzz 1 1000000)

# The 6809 (cpu/m6809) against what Motorola's manuals say of its instructions, their clocks and its interrupts.
add_executable(m6809test m6809test.c)
set_target_properties(m6809test PROPERTIES C_STANDARD 11)
target_compile_options(m6809test PRIVATE -Wall -Wextra -O1)
target_link_libraries(m6809test arqulators-m6809)
add_test(NAME m6809 COMMAND m6809test)

# The 68EC020 (cpu/m68020) by random programs, and its clocks beside the manual's tables (tests/m68020test.c).
add_executable(m68020fuzz m68020fuzz.c)
add_executable(m68020test m68020test.c)
foreach(form m68020fuzz m68020test)
	set_target_properties(${form} PROPERTIES C_STANDARD 11)
	target_compile_options(${form} PRIVATE -Wall -Wextra -Wno-unused-function -O1)
	target_link_libraries(${form} arqulators-m68020)
endforeach()
add_test(NAME m68020 COMMAND m68020fuzz 1 1000000)
set_tests_properties(m68020 PROPERTIES PASS_REGULAR_EXPRESSION
	"1000000 pc=c4cfae50 sr=2419 d0=298d371f d1=dced4bae d2=436d6a45 d3=dcf69f39 d4=cf26d3f6 d5=e4c3f8ea d6=76265f3e d7=89f408e4 a0=396250c6 a1=7dfc703d a2=fc00af14 a3=56823753 a4=bfe41f7c a5=48f757d1 a6=2e21ebfc a7=b6d59524 sp=6c74d0b6,b6d5952c,9217e3f4 vbr=00000000 stop=0 halt=0 clock=13627916 hash=994f076ab8ec43a9")
add_test(NAME m68020-manual COMMAND m68020test)

# Save states for the CPUs from elsewhere (a file, a netplay host): the Z80, 68000, 6502, ARM, SH-2,
# MCS-48, V30MZ, TLCS-900/H, 68EC020 and uPD7810 given spoilt states, each brought into range by its Loaded (the SH-2's in
# sh2StateAction), which must change nothing in a state the CPU saved itself (tests/cpustatefuzz.c).
# Built with -fsanitize=address,undefined in CMAKE_C_FLAGS it also stops at a read past a table, a
# bool that is neither 0 nor 1, a time that overflows, or a shift or read the random code makes that
# C leaves undefined. The SH-2's machine is in the test: the sh2config.h made here gives it to the
# SH-2's sources.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/cpustatefuzz-sh2/sh2config.h
	"#define CPUSTATEFUZZ_SH2CONFIG 1\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/cpustatefuzz.c\"\n")
add_executable(cpustatefuzz cpustatefuzz.c)
set_target_properties(cpustatefuzz PROPERTIES C_STANDARD 11)
target_compile_options(cpustatefuzz PRIVATE -Wall -Wextra -Wno-unused-function -O1)
target_include_directories(cpustatefuzz PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/cpustatefuzz-sh2)
target_link_libraries(cpustatefuzz arqulators-z80 arqulators-m68k arqulators-m6502 arqulators-arm arqulators-sh2
	arqulators-mcs48 arqulators-v30 arqulators-tlcs900 arqulators-m68020 arqulators-upd7810)
add_test(NAME cpu-states COMMAND cpustatefuzz 1 300)

# Disc images made to break disc/'s readers (tests/discfuzz.c): too many files in a cue sheet, a track
# with no file, a .ccd that names its track again and again, lists that name themselves, a CHD whose hunks
# aren't whole frames, a zip whose Zip64 size is past what an int64_t holds, .pbp tables that place their
# audio tracks past the image or all at one start; and a good image of each kind.
add_executable(discfuzz discfuzz.c)
set_target_properties(discfuzz PROPERTIES C_STANDARD 11)
target_compile_options(discfuzz PRIVATE -Wall -Wextra -O1)
target_link_libraries(discfuzz arqulators-disc)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/discfuzz-files)
add_test(NAME disc-images COMMAND discfuzz ${CMAKE_CURRENT_BINARY_DIR}/discfuzz-files)

# A .gdi and a .cdi in a .7z and a .zip, opened each way (tests/gdarchive.c).
add_executable(gdarchive gdarchive.c ${CMAKE_CURRENT_SOURCE_DIR}/../disc/gdimage.c)
set_target_properties(gdarchive PROPERTIES C_STANDARD 11)
target_compile_options(gdarchive PRIVATE -Wall -Wextra -O1)
target_link_libraries(gdarchive arqulators-disc)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/gdarchive-files)
add_test(NAME gd-archives COMMAND gdarchive ${CMAKE_CURRENT_BINARY_DIR}/gdarchive-files)

# Whether a file out of a .zip is what was put in (tests/zipcheck.c).
add_executable(zipcheck zipcheck.c ${CMAKE_CURRENT_SOURCE_DIR}/../app/zipcheck.c)
set_target_properties(zipcheck PROPERTIES C_STANDARD 11)
target_compile_options(zipcheck PRIVATE -Wall -Wextra -O1)
target_link_libraries(zipcheck arqulators-archive)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/zipcheck-files)
add_test(NAME zip-damage COMMAND zipcheck ${CMAKE_CURRENT_BINARY_DIR}/zipcheck-files)

# xdelta patches (tests/xdeltafuzz.c): made by xdelta3 3.0.11 from LICENSE, with each compression it
# reads, applied and compared, then spoilt.
add_executable(xdeltafuzz xdeltafuzz.c)
set_target_properties(xdeltafuzz PROPERTIES C_STANDARD 11)
target_compile_options(xdeltafuzz PRIVATE -Wall -Wextra -O1)
target_link_libraries(xdeltafuzz arqulators-libretro)
foreach(compression none djw lzma)
	add_test(NAME xdelta-${compression} COMMAND xdeltafuzz ${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE
		${CMAKE_CURRENT_SOURCE_DIR}/xdelta/${compression}.xdelta ${CMAKE_CURRENT_SOURCE_DIR}/xdelta/patched.txt 2000)
endforeach()

# Floppy images: their sectors read back from the cells, writes, and spoilt files (tests/disktest.c).
add_executable(disktest disktest.c)
set_target_properties(disktest PROPERTIES C_STANDARD 11)
target_compile_options(disktest PRIVATE -Wall -Wextra -O1)
target_link_libraries(disktest arqulators-floppy arqulators-common)
add_test(NAME floppy-images COMMAND disktest)

# Western Digital's floppy controllers, driven by their registers on a made-up disk (tests/wd179xtest.c).
add_executable(wd179xtest wd179xtest.c)
set_target_properties(wd179xtest PROPERTIES C_STANDARD 11)
target_compile_options(wd179xtest PRIVATE -Wall -Wextra -O1)
target_link_libraries(wd179xtest arqulators-floppy)
add_test(NAME wd179x COMMAND wd179xtest)

# A core's floppy disks, their playlists, states and kept writes, with a pretend frontend (tests/diskstest.c).
add_executable(diskstest diskstest.c)
set_target_properties(diskstest PROPERTIES C_STANDARD 11)
target_compile_options(diskstest PRIVATE -Wall -Wextra -O1)
target_link_libraries(diskstest arqulators-disks arqulators-archive)
add_test(NAME disks COMMAND diskstest ${CMAKE_CURRENT_BINARY_DIR})

# A core's cassettes: playlists, a set's others, disk control and states (tests/tapestest.c).
add_executable(tapestest tapestest.c)
set_target_properties(tapestest PROPERTIES C_STANDARD 11)
target_compile_options(tapestest PRIVATE -Wall -Wextra -O1)
target_link_libraries(tapestest arqulators-tapes arqulators-archive)
add_test(NAME tapes COMMAND tapestest ${CMAKE_CURRENT_BINARY_DIR})

# The uPD765 disk controller on disks made there
add_executable(upd765test upd765test.c)
target_link_libraries(upd765test arqulators-floppy)
add_test(NAME upd765 COMMAND upd765test)
add_executable(i8271test i8271test.c)
target_link_libraries(i8271test arqulators-floppy)
add_test(NAME i8271 COMMAND i8271test)

# Tape images and the pulses they play, and spoilt ones (tests/tapetest.c).
add_executable(tapetest tapetest.c)
set_target_properties(tapetest PROPERTIES C_STANDARD 11)
target_compile_options(tapetest PRIVATE -Wall -Wextra -O1)
target_link_libraries(tapetest arqulators-tape)
add_test(NAME tape-images COMMAND tapetest)

# The gfx tests run on the machine's Vulkan. They have their own folder because it enables C++. The tests
# above build without C++, so arqulators-spirv is built on its own for them, while this folder builds it
# as part of the main build.
add_subdirectory(gfx)

# The 6845's counts, for each make of it (tests/mc6845test.c)
add_executable(mc6845test mc6845test.c)
target_compile_options(mc6845test PRIVATE -Wall -Wextra)
target_link_libraries(mc6845test arqulators-mc6845)
add_test(NAME mc6845 COMMAND mc6845test)
# And interlaced, with the registers the BBC Micro's firmware gives it (tests/mc6845interlacetest.c)
add_executable(mc6845interlacetest mc6845interlacetest.c)
target_compile_options(mc6845interlacetest PRIVATE -Wall -Wextra)
target_compile_definitions(mc6845interlacetest PRIVATE MC6845_INTERLACE=1)
target_link_libraries(mc6845interlacetest arqulators-mc6845)
add_test(NAME mc6845-interlace COMMAND mc6845interlacetest)
add_executable(mc6845fieldstest mc6845interlacetest.c)
target_compile_options(mc6845fieldstest PRIVATE -Wall -Wextra)
target_compile_definitions(mc6845fieldstest PRIVATE MC6845_INTERLACE=2)
target_link_libraries(mc6845fieldstest arqulators-mc6845)
add_test(NAME mc6845-fields COMMAND mc6845fieldstest)

# The uPD7220's drawing and time against NEC's manuals (tests/upd7220test.c)
add_executable(upd7220test upd7220test.c)
target_compile_options(upd7220test PRIVATE -Wall -Wextra)
target_link_libraries(upd7220test arqulators-upd7220 m)
add_test(NAME upd7220 COMMAND upd7220test)

# The Z80's CTC and DMA (tests/z80iotest.c)
add_executable(z80iotest z80iotest.c)
set_target_properties(z80iotest PROPERTIES C_STANDARD 11)
target_compile_options(z80iotest PRIVATE -Wall -Wextra)
target_link_libraries(z80iotest arqulators-z80io)
add_test(NAME z80io COMMAND z80iotest)

# The V9938 (vdp/v9938): its pictures, sprites, commands and their times, and crafted states
add_executable(v9938test v9938test.c)
target_link_libraries(v9938test arqulators-v9938)
add_test(NAME v9938 COMMAND v9938test 1)

# 3Dfx's SST-1 against its specification (tests/sst1test.c)
add_executable(sst1test sst1test.c)
target_compile_options(sst1test PRIVATE -Wall -Wextra)
target_link_libraries(sst1test arqulators-sst1)
add_test(NAME sst1 COMMAND sst1test)

# The V9990 (vdp/v9990) by its manuals: its modes, sprites, cursors, commands, interrupts, and crafted states
add_executable(v9990test v9990test.c)
target_link_libraries(v9990test arqulators-v9990)
add_test(NAME v9990 COMMAND v9990test 1)

# Divisions of times without a 64-bit processor's instruction (common/over.h), against the compiler's (tests/overtest.c).
add_executable(overtest overtest.c)
set_target_properties(overtest PROPERTIES C_STANDARD 11)
target_compile_options(overtest PRIVATE -Wall -Wextra -O2)
target_link_libraries(overtest arqulators-common)
add_test(NAME over COMMAND overtest)

# Intel's support chips (io/intel): their data sheets' waveforms and tables, the timer run at once against a clock at a
# time, and save states (tests/inteltest.c).
add_executable(inteltest inteltest.c)
set_target_properties(inteltest PROPERTIES C_STANDARD 11)
target_compile_options(inteltest PRIVATE -Wall -Wextra -O1)
target_link_libraries(inteltest arqulators-intelio)
add_test(NAME intelio COMMAND inteltest 1 200000)

# The on-screen keyboard: two thumbs, one highlight, its states and older ones (tests/osktest.c).
add_executable(osktest osktest.c)
set_target_properties(osktest PROPERTIES C_STANDARD 11)
target_compile_options(osktest PRIVATE -Wall -Wextra)
target_link_libraries(osktest arqulators-libretro)
add_test(NAME osk COMMAND osktest)
