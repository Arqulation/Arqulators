cmake_minimum_required(VERSION 3.13)
project(arqulators C)

# Code generators: header-only, included as "a64/emit.h", "x64/emit.h" or "a32/emit.h".
add_library(arqulators-emit INTERFACE)
target_include_directories(arqulators-emit INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/emit)

# Small header-only pieces any part of an emulator may use: the CRC-32 (common/crc32.h), SHA-256
# (common/sha256.h) and MD5 (common/md5.h).
add_library(arqulators-common INTERFACE)
target_include_directories(arqulators-common INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/common)

# The ARM CPU (cpu/arm): include files an emulator builds into its own sources with its bus defined.
add_library(arqulators-arm INTERFACE)
target_include_directories(arqulators-arm INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/arm)

# The Motorola 68000 (cpu/m68k), the same way: m68k.h has its registers, m68k.inc its instructions.
add_library(arqulators-m68k INTERFACE)
target_include_directories(arqulators-m68k INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/m68k)

# The Motorola 68EC020 (cpu/m68020), the same way: m68020.h has its registers, m68020.inc its instructions.
add_library(arqulators-m68020 INTERFACE)
target_include_directories(arqulators-m68020 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/m68020)

# The Zilog Z80 (cpu/z80), the same way: z80.h has its registers, z80.inc its instructions.
add_library(arqulators-z80 INTERFACE)
target_include_directories(arqulators-z80 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/z80)

# The 6502 family (cpu/m6502), the same way: m6502.h has its registers, m6502.inc its instructions.
add_library(arqulators-m6502 INTERFACE)
target_include_directories(arqulators-m6502 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/m6502)

# Mitsubishi's M37702 (cpu/m37702), Namco's C69 to C76, the same way: m37702.h has its state, m37702.inc its
# instructions.
add_library(arqulators-m37702 INTERFACE)
target_include_directories(arqulators-m37702 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/m37702)

# Hitachi's H8/300H (cpu/h8), as the H8/3007 and the H8/3002: a library, whose state is the board's.
add_library(arqulators-h8 STATIC cpu/h8/h8300h.c)
target_include_directories(arqulators-h8 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/cpu/h8)
set_target_properties(arqulators-h8 PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-h8 PRIVATE -Wall -Wextra)

# Panasonic's MN10200 (cpu/mn10200): mn10200.h has its state, mn10200.inc its instructions.
add_library(arqulators-mn10200 INTERFACE)
target_include_directories(arqulators-mn10200 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/mn10200)

# Analog Devices' ADSP-2105 and 2181 (cpu/adsp21xx).
add_library(arqulators-adsp21xx STATIC cpu/adsp21xx/adsp21xx.c)
target_include_directories(arqulators-adsp21xx PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/cpu/adsp21xx)
set_target_properties(arqulators-adsp21xx PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-adsp21xx PRIVATE -Wall -Wextra)

# Motorola's 6809 (cpu/m6809), the same way: m6809.h has its registers, m6809.inc its instructions.
add_library(arqulators-m6809 INTERFACE)
target_include_directories(arqulators-m6809 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/m6809)

# The 65C816 (cpu/w65816), the same way: w65816.h has its registers, w65816.inc its instructions.
add_library(arqulators-w65816 INTERFACE)
target_include_directories(arqulators-w65816 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/w65816)

# Intel's MCS-48 (cpu/mcs48), the 8048 family, the same way: mcs48.h has its registers, mcs48.inc its
# instructions.
add_library(arqulators-mcs48 INTERFACE)
target_include_directories(arqulators-mcs48 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/mcs48)

# NEC's V810 (cpu/v810), the same way: v810.h has its registers, v810.inc its instructions, and v810jit.inc the recompiler
# that a machine may have too.
add_library(arqulators-v810 INTERFACE)
target_include_directories(arqulators-v810 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/v810)

# The NEC V60 (cpu/v60), the same way: v60.h has its registers, v60.inc its instructions. The file that
# includes it is built with -ffp-contract=off.
add_library(arqulators-v60 INTERFACE)
target_include_directories(arqulators-v60 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/v60)

# The NEC V20, V30 and V33, and the V25 and V35 with their timers, DMA and interrupts (cpu/nec), the same way: nec.h has
# their state, nec.inc their instructions.
add_library(arqulators-nec INTERFACE)
target_include_directories(arqulators-nec INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/nec)

# The NEC uPD7810 family (cpu/upd7810), the same way: upd7810.h has its state, upd7810.inc its instructions, timers,
# serial channel, converter and interrupts.
add_library(arqulators-upd7810 INTERFACE)
target_include_directories(arqulators-upd7810 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/upd7810)

# The NEC V30MZ (cpu/v30), the same way: v30.h has its registers, v30.inc its instructions.
add_library(arqulators-v30 INTERFACE)
target_include_directories(arqulators-v30 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/v30)

# Intel's x86 family (cpu/x86), the same way: x86.h has its registers, x86.inc its instructions. The 8086 and
# 8088 so far.
add_library(arqulators-x86 INTERFACE)
target_include_directories(arqulators-x86 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/x86)

# Intel's support chips (io/intel): the 8237A DMA controller, 8253 and 8254 timers, 8255A ports and 8259A interrupt
# controller, each with its own header.
add_library(arqulators-intelio STATIC EXCLUDE_FROM_ALL io/intel/i8237.c io/intel/i8253.c io/intel/i8259.c)
target_include_directories(arqulators-intelio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/io/intel)
set_target_properties(arqulators-intelio PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# The Toshiba TLCS-900/H (cpu/tlcs900), the same way: tlcs900.h has its registers, tlcs900.inc its
# instructions.
add_library(arqulators-tlcs900 INTERFACE)
target_include_directories(arqulators-tlcs900 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/tlcs900)

# The SN76489 sound chip (snd/sn76489) and the TMS9918 video chip (vdp/tms9918), the same way: each
# one's .h has its state, its .inc its steps.
add_library(arqulators-sn76489 INTERFACE)
target_include_directories(arqulators-sn76489 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/sn76489)
add_library(arqulators-v9938 INTERFACE)
target_include_directories(arqulators-v9938 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/vdp/v9938)
add_library(arqulators-tms9918 INTERFACE)
target_include_directories(arqulators-tms9918 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/vdp/tms9918)

# The OPN's FM part (snd/opn), the YM2612 and YM3438, the same way: opn.h has its state, opn.inc its steps.
add_library(arqulators-opn INTERFACE)
target_include_directories(arqulators-opn INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/opn)

# The OPLL (snd/opll), the YM2413 and the VRC7's, the same way: opll.h has its state, opll.inc its steps.
add_library(arqulators-opll INTERFACE)
target_include_directories(arqulators-opll INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/opll)

# The OPL (snd/opl), the YM3526 and the Y8950, the same way: opl.h has its state, opl.inc its steps.
add_library(arqulators-opl INTERFACE)
target_include_directories(arqulators-opl INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/opl)

# The OPM (snd/opm), the YM2151, the same way: opm.h has its state, opm.inc its steps.
add_library(arqulators-opm INTERFACE)
target_include_directories(arqulators-opm INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/opm)

# Philips' SAA1099 (snd/saa1099), as in the SAM Coupé.
add_library(arqulators-saa1099 STATIC EXCLUDE_FROM_ALL snd/saa1099/saa1099.c)
target_include_directories(arqulators-saa1099 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/snd/saa1099)
set_target_properties(arqulators-saa1099 PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# The AY-3-8910 family of PSGs (snd/ay8910), the same way: ay8910.h has its state, ay8910.inc its steps.
add_library(arqulators-ay8910 INTERFACE)
target_include_directories(arqulators-ay8910 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/ay8910)

# The 6845 CRT controller and its makes (vdp/mc6845): mc6845.h has its state and its step, inlined.
add_library(arqulators-mc6845 STATIC EXCLUDE_FROM_ALL vdp/mc6845/mc6845.c)
target_include_directories(arqulators-mc6845 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/vdp/mc6845)
set_target_properties(arqulators-mc6845 PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# NEC's uPD7220A graphics display controller (vdp/upd7220): its commands, syncs and drawing; the memory and the picture are the machine's.
add_library(arqulators-upd7220 STATIC EXCLUDE_FROM_ALL vdp/upd7220/upd7220.c)
target_include_directories(arqulators-upd7220 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/vdp/upd7220)
set_target_properties(arqulators-upd7220 PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# The Z80's own CTC and DMA (io/z80): z80ctc.h and z80dma.h.
add_library(arqulators-z80io STATIC EXCLUDE_FROM_ALL io/z80/z80ctc.c io/z80/z80dma.c)
target_include_directories(arqulators-z80io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/io/z80)
set_target_properties(arqulators-z80io PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# The 6522 VIA (io/m6522), the same way: m6522.h has its state, m6522.inc its steps.
add_library(arqulators-m6522 INTERFACE)
target_include_directories(arqulators-m6522 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/io/m6522)

# Oki's MSM6295 ADPCM chip (snd/msm6295), the same way: msm6295.h has its state, msm6295.inc its steps.
add_library(arqulators-msm6295 INTERFACE)
target_include_directories(arqulators-msm6295 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/msm6295)

# Namco's C352 (snd/c352), the same way: c352.h has its state, c352.inc its steps.
add_library(arqulators-c352 INTERFACE)
target_include_directories(arqulators-c352 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/c352)

# Sega's MultiPCM (snd/multipcm): multipcm.h has its state and its functions, in a source compiled into the
# emulator.
add_library(arqulators-multipcm INTERFACE)
target_include_directories(arqulators-multipcm INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/multipcm)
target_sources(arqulators-multipcm INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/multipcm/multipcm.c)

# The YM2608 (snd/opna) on the OPN's FM part, without its PSG: a library, whose state is the machine's.
add_library(arqulators-opna STATIC snd/opna/opna.c snd/opna/deltat.c)
target_include_directories(arqulators-opna PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/snd/opna)
set_target_properties(arqulators-opna PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-opna PRIVATE -Wall -Wextra)
target_link_libraries(arqulators-opna PUBLIC arqulators-opn m)

# The YM2610 and YM2610B (snd/opnb), the same way.
add_library(arqulators-opnb STATIC snd/opnb/opnb.c)
target_include_directories(arqulators-opnb PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/snd/opnb)
set_target_properties(arqulators-opnb PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-opnb PRIVATE -Wall -Wextra)
target_link_libraries(arqulators-opnb PUBLIC arqulators-opn m)

# Zoom's ZSG-2 (snd/zsg2) and Texas Instruments' TMS57002 (snd/tms57002), the same way: Taito's Zoom sound boards.
add_library(arqulators-zoom STATIC snd/zsg2/zsg2.c snd/tms57002/tms57002.c)
target_include_directories(arqulators-zoom PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/snd/zsg2 ${CMAKE_CURRENT_SOURCE_DIR}/snd/tms57002)
set_target_properties(arqulators-zoom PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-zoom PRIVATE -Wall -Wextra)

# Yamaha's YMF271 (snd/ymf271) and YMZ280B (snd/ymz280b) and Konami's 054539 (snd/k054539), the same way.
foreach(chip ymf271 ymz280b k054539)
	add_library(arqulators-${chip} STATIC snd/${chip}/${chip}.c)
	target_include_directories(arqulators-${chip} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/snd/${chip})
	set_target_properties(arqulators-${chip} PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
	target_compile_options(arqulators-${chip} PRIVATE -Wall -Wextra -ffp-contract=off)
	target_link_libraries(arqulators-${chip} PUBLIC m)
endforeach()

# The OPL4 (snd/opl4), the YMF278B with a YMF262 (OPL3) in it: a library, whose state is the machine's.
add_library(arqulators-opl4 STATIC snd/opl4/ymf262.c snd/opl4/ymf278b.c)
target_include_directories(arqulators-opl4 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/snd/opl4)
set_target_properties(arqulators-opl4 PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-opl4 PRIVATE -Wall -Wextra)
target_link_libraries(arqulators-opl4 PUBLIC m)

# A General MIDI synthesizer for SoundFont 2 files (snd/gm): a library, whose state is the machine's.
add_library(arqulators-gm STATIC EXCLUDE_FROM_ALL snd/gm/gm.c)
target_include_directories(arqulators-gm PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/snd/gm)
set_target_properties(arqulators-gm PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-gm PRIVATE -O2 -Wall -Wextra)
target_link_libraries(arqulators-gm PUBLIC m)

# Roland's MT-32 and CM-32L (snd/mt32), ported from Munt: a library, whose state is the machine's.
add_library(arqulators-mt32 STATIC EXCLUDE_FROM_ALL snd/mt32/mt32.c)
target_include_directories(arqulators-mt32 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/snd/mt32)
set_target_properties(arqulators-mt32 PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
# (Without joined multiplications and additions it sounds the same, to the bit, on every processor)
target_compile_options(arqulators-mt32 PRIVATE -O2 -ffp-contract=off -Wall -Wextra)
target_link_libraries(arqulators-mt32 PUBLIC m)

# 3Dfx's SST-1, the Voodoo Graphics (vdp/sst1): a library, whose state and memory are the machine's.
add_library(arqulators-sst1 STATIC EXCLUDE_FROM_ALL vdp/sst1/sst1.c)
target_include_directories(arqulators-sst1 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/vdp/sst1)
target_link_libraries(arqulators-sst1 PUBLIC Threads::Threads)
set_target_properties(arqulators-sst1 PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-sst1 PRIVATE -Wall -Wextra -O3 -ffp-contract=off -fno-math-errno -fno-trapping-math)
if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
	# (Its loops of eight pixels are for vectors: they aren't to be unrolled before they are those)
	target_compile_options(arqulators-sst1 PRIVATE "SHELL:--param max-completely-peel-times=4")
endif()

# The V9990 (vdp/v9990): a library, whose state is the machine's.
add_library(arqulators-v9990 STATIC vdp/v9990/v9990.c)
target_include_directories(arqulators-v9990 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/vdp/v9990)
set_target_properties(arqulators-v9990 PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-v9990 PRIVATE -Wall -Wextra)

# Capcom's QSound (snd/qsound), the same way: qsound.h has its state, qsound.inc its steps.
add_library(arqulators-qsound INTERFACE)
target_include_directories(arqulators-qsound INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/qsound)

# Konami's SCC (snd/scc), the K051649, the same way: scc.h has its state, scc.inc its steps.
add_library(arqulators-scc INTERFACE)
target_include_directories(arqulators-scc INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/scc)

# General Instrument's SP0256 speech processor and SPB640 speech buffer (snd/sp0256), the same way:
# sp0256.h has its state, sp0256.inc its steps.
add_library(arqulators-sp0256 INTERFACE)
target_include_directories(arqulators-sp0256 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/sp0256)

# Sega's SCSP (snd/scsp), the same way: scsp.h has its state, scsp.inc its steps.
add_library(arqulators-scsp INTERFACE)
target_include_directories(arqulators-scsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/snd/scsp)

# The Hitachi SH-2 (cpu/sh2) with its recompiler: sources compiled into the emulator, which has the
# machine's side in its own sh2config.h (the bus areas, the events, the mode). The slave runs on a
# libco coroutine in Exact (deps/libco).
add_library(arqulators-sh2 INTERFACE)
target_include_directories(arqulators-sh2 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/sh2 ${CMAKE_CURRENT_SOURCE_DIR}/deps/libco)
target_sources(arqulators-sh2 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cpu/sh2/sh2.c ${CMAKE_CURRENT_SOURCE_DIR}/cpu/sh2/sh2jit.c
	${CMAKE_CURRENT_SOURCE_DIR}/cpu/sh2/sh2jit/a64/backend.c ${CMAKE_CURRENT_SOURCE_DIR}/cpu/sh2/sh2jit/x64/backend.c
	${CMAKE_CURRENT_SOURCE_DIR}/cpu/sh2/sh2jit/a32/backend.c ${CMAKE_CURRENT_SOURCE_DIR}/deps/libco/libco.c)
target_link_libraries(arqulators-sh2 INTERFACE arqulators-emit)

# zlib, as ZLIB::ZLIB for Arqulators' libretro pieces, its archive reading and the emulators: the
# system's, or with ARQULATORS_STATIC_ZLIB zlib 1.3.2 from deps/zlib (unchanged from the release),
# built static, for builds without a sysroot or a system zlib.
option(ARQULATORS_STATIC_ZLIB "Build zlib from deps/zlib, static, instead of using the system's" OFF)
if(NOT TARGET ZLIB::ZLIB)
	if(ARQULATORS_STATIC_ZLIB)
		add_library(arqulators-zlib STATIC EXCLUDE_FROM_ALL deps/zlib/adler32.c deps/zlib/compress.c deps/zlib/crc32.c
			deps/zlib/deflate.c deps/zlib/gzclose.c deps/zlib/gzlib.c deps/zlib/gzread.c deps/zlib/gzwrite.c
			deps/zlib/infback.c deps/zlib/inffast.c deps/zlib/inflate.c deps/zlib/inftrees.c deps/zlib/trees.c
			deps/zlib/uncompr.c deps/zlib/zutil.c)
		target_include_directories(arqulators-zlib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/zlib)
		# What zlib's own build writes into zconf.h; public, as it decides z_off_t for every user too.
		include(CheckIncludeFile)
		check_include_file(unistd.h ARQULATORS_HAVE_UNISTD_H)
		check_include_file(stdarg.h ARQULATORS_HAVE_STDARG_H)
		target_compile_definitions(arqulators-zlib PUBLIC $<$<BOOL:${ARQULATORS_HAVE_UNISTD_H}>:HAVE_UNISTD_H=1>
			$<$<BOOL:${ARQULATORS_HAVE_STDARG_H}>:HAVE_STDARG_H=1>)
		target_compile_options(arqulators-zlib PRIVATE -w -O2)
		set_target_properties(arqulators-zlib PROPERTIES POSITION_INDEPENDENT_CODE ON)
		add_library(ZLIB::ZLIB ALIAS arqulators-zlib)
	else()
		find_package(ZLIB REQUIRED)
		set_target_properties(ZLIB::ZLIB PROPERTIES IMPORTED_GLOBAL TRUE)  # (seen by the emulator too)
	endif()
endif()

# Floppy disk images (floppy): .ipf, .adf, .st, .trd, .scl, .d88 and .dsk as the cells a drive's head reads; Western Digital's
# controllers (wd179x.h), NEC's uPD765 (upd765.h) and Intel's 8271 (i8271.h), which
# read them.
add_library(arqulators-floppy STATIC EXCLUDE_FROM_ALL floppy/disk.c floppy/fdi.c floppy/ipf.c floppy/wd179x.c floppy/upd765.c floppy/i8271.c)
target_include_directories(arqulators-floppy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/floppy)
target_link_libraries(arqulators-floppy PRIVATE arqulators-common)
set_target_properties(arqulators-floppy PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# Cassette images (tape): .tap, .tzx, .cdt, .cas and .uef as the pulses a computer's tape input hears.
add_library(arqulators-tape STATIC EXCLUDE_FROM_ALL tape/tape.c tape/record.c)
target_include_directories(arqulators-tape PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tape)
target_link_libraries(arqulators-tape PRIVATE ZLIB::ZLIB)
set_target_properties(arqulators-tape PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# Pieces a libretro core shares: options, soft patches, worker threads, stick calibration, reading
# files and reporting a game that didn't load (files), an on-screen keyboard (osk) and a computer's keys
# on the player's keyboard and pad (keys), the NTSC and PAL composite filter, copying what the emulators'
# old arm names left to the new ones (migrate), and Link Mode's cable and second console (linkmode,
# linksession, pair: docs/LINK.md).
find_package(Threads REQUIRED)
add_library(arqulators-libretro STATIC libretro/options.c libretro/patch.c libretro/workers.c libretro/stick.c
	libretro/files.c libretro/osk.c libretro/oskpc.c libretro/keys.c libretro/composite.c libretro/migrate.c libretro/linkmode.c
	libretro/linksession.c libretro/pair.c libretro/xdelta.c)
target_include_directories(arqulators-libretro PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/libretro)
target_link_libraries(arqulators-libretro PUBLIC arqulators-common ZLIB::ZLIB Threads::Threads m
	PRIVATE arqulators-archive)  # (its LZMA decoder, for xdelta patches)
set_target_properties(arqulators-libretro PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
# The composite filter's tables are worked out in floats when it starts: without fused multiply-add, which
# ARM compilers use by default and x86-64 can't, they come out the same on every CPU.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
	set_source_files_properties(libretro/composite.c PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
endif()
# The version script that keeps a core's exports to retro_*.
get_directory_property(ARQULATORS_PARENT PARENT_DIRECTORY)
if(ARQULATORS_PARENT)
	set(ARQULATORS_LINK_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/libretro/link.T PARENT_SCOPE)
endif()

# RetroArch's archive reading (deps/libretro-common and the LZMA SDK's 7z decoder in deps/7zip), for
# games in a .zip or .7z. The app uses it too.
if(NOT TARGET arqulators-archive)
	file(GLOB_RECURSE ARQULATORS_ARCHIVE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/deps/libretro-common/*.c
		${CMAKE_CURRENT_SOURCE_DIR}/deps/7zip/*.c)
	add_library(arqulators-archive STATIC EXCLUDE_FROM_ALL ${ARQULATORS_ARCHIVE_SOURCES})
	target_include_directories(arqulators-archive PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/libretro-common/include
		PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/deps)
	target_compile_definitions(arqulators-archive PRIVATE HAVE_ZLIB HAVE_7ZIP)
	target_compile_options(arqulators-archive PRIVATE -w -O2)
	set_target_properties(arqulators-archive PROPERTIES POSITION_INDEPENDENT_CODE ON)
	target_link_libraries(arqulators-archive PUBLIC ZLIB::ZLIB)
endif()

# A game's floppy disks for a libretro core (libretro/disks.h): playlists, archives, disk control, and what's written.
add_library(arqulators-disks STATIC EXCLUDE_FROM_ALL libretro/disks.c)
target_link_libraries(arqulators-disks PUBLIC arqulators-floppy arqulators-libretro PRIVATE arqulators-archive)
set_target_properties(arqulators-disks PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# A game's cassettes for a libretro core (libretro/tapes.h): playlists, archives, a set's other sides, disk control.
add_library(arqulators-tapes STATIC EXCLUDE_FROM_ALL libretro/tapes.c)
target_link_libraries(arqulators-tapes PUBLIC arqulators-tape arqulators-libretro PRIVATE arqulators-archive)
set_target_properties(arqulators-tapes PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# Link Mode Together's second console (libretro/pair.h, docs/LINK.md): the objects of OBJECTS (an object
# library of the core and its libretro frontend, built with ARQ_PAIR_COPY defined), with Arqulators'
# libretro pieces and archive reading, linked into one object whose names are its own but its libretro
# functions, renamed arqpair_retro_* (cmake/pair.cmake). OUTPUT is set to the object's path, to add to the
# libretro core's and the app's sources; the target <OBJECTS>_object builds it.
set(ARQULATORS_PAIR_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/cmake/pair.cmake CACHE INTERNAL "")
function(arqulators_pair_object objects output)
	set(object ${CMAKE_CURRENT_BINARY_DIR}/${objects}.o)
	set(target "")
	if(CMAKE_C_COMPILER_TARGET)
		set(target --target=${CMAKE_C_COMPILER_TARGET})
	endif()
	target_compile_definitions(${objects} PRIVATE ARQ_PAIR_COPY)
	# (Apple's linker takes each archive whole by name, and does the renaming itself: there is no objcopy)
	if(APPLE)
		# (Apple's compiler makes a global without an initialiser "common", which ld -r leaves global, so the
		# two copies' would become one)
		foreach(part ${objects} arqulators-libretro arqulators-archive)
			target_compile_options(${part} PRIVATE -fno-common)
		endforeach()
		foreach(arch ${CMAKE_OSX_ARCHITECTURES})
			list(APPEND target -arch ${arch})
		endforeach()
		if(CMAKE_OSX_SYSROOT) # (iOS: the objects are for the SDK's platform)
			list(APPEND target -isysroot ${CMAKE_OSX_SYSROOT})
		endif()
		if(CMAKE_OSX_DEPLOYMENT_TARGET AND CMAKE_SYSTEM_NAME STREQUAL "iOS")
			list(APPEND target -miphoneos-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET})
		endif()
		set(whole -Wl,-force_load,$<TARGET_FILE:arqulators-libretro> -Wl,-force_load,$<TARGET_FILE:arqulators-archive>)
		string(REPLACE ";" " " flat "${target}")
		set(rename -DAPPLE_CC=${CMAKE_C_COMPILER} "-DAPPLE_TARGET=${flat}")
	else()
		set(whole -Wl,--whole-archive $<TARGET_FILE:arqulators-libretro> $<TARGET_FILE:arqulators-archive> -Wl,--no-whole-archive)
		set(rename -DOBJCOPY=${CMAKE_OBJCOPY})
	endif()
	add_custom_command(OUTPUT ${object}
		COMMAND ${CMAKE_C_COMPILER} ${target} -r -nostdlib -o ${object}.whole $<TARGET_OBJECTS:${objects}> ${whole}
		COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} ${rename} -DIN=${object}.whole -DOUT=${object}
			-P ${ARQULATORS_PAIR_SCRIPT}
		DEPENDS ${objects} arqulators-libretro arqulators-archive $<TARGET_OBJECTS:${objects}> ${ARQULATORS_PAIR_SCRIPT}
		COMMAND_EXPAND_LISTS VERBATIM)
	add_custom_target(${objects}_object DEPENDS ${object})
	set_source_files_properties(${object} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
	set(${output} ${object} PARENT_SCOPE)
endfunction()

# libchdr (deps/libchdr, with its zstd, LZMA and miniz), for CHD discs: chdr-static, and miniz. An
# emulator sets libchdr's options (MINIZ_DEFLATE_APIS and so on) before it adds Arqulators.
option(ARQULATORS_CHDR_ZLIB "Inflate CHD hunks with zlib (ZLIB::ZLIB) rather than miniz" ON)
if(NOT TARGET chdr-static)
	# (miniz's zip reading for archives, and its deflate for arqPSX's PNGs)
	set(MINIZ_DEFLATE_APIS ON CACHE BOOL "" FORCE)
	set(MINIZ_ARCHIVE_APIS ON CACHE BOOL "" FORCE)
	# zlib inflates faster than miniz; libchdr's find_package(ZLIB) finds ZLIB::ZLIB through cmake/.
	set(WITH_SYSTEM_ZLIB ${ARQULATORS_CHDR_ZLIB} CACHE BOOL "" FORCE)
	list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
	add_subdirectory(deps/libchdr EXCLUDE_FROM_ALL)
endif()
# miniz itself, which libchdr leaves out when it uses zlib
if(NOT TARGET miniz)
	add_subdirectory(deps/libchdr/deps/miniz-3.1.1 EXCLUDE_FROM_ALL)
endif()

# A hard disk on an ATA bus, out of a CHD (io/ata): a library, whose state is the machine's.
add_library(arqulators-ata STATIC EXCLUDE_FROM_ALL io/ata/ata.c)
target_include_directories(arqulators-ata PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/io/ata)
target_link_libraries(arqulators-ata PRIVATE chdr-static)
set_target_properties(arqulators-ata PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-ata PRIVATE -O2 -Wall -Wextra)

# A .zip's members read where they are (disc/inplace.h): the discs in archives below, and the other files
# a game brings in its zip (arqSNES's MSU-1 tracks).
add_library(arqulators-zip STATIC EXCLUDE_FROM_ALL disc/inplace.c)
target_include_directories(arqulators-zip PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/disc
	PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/deps/libchdr/deps/miniz-3.1.1)
target_link_libraries(arqulators-zip PUBLIC miniz Threads::Threads)
target_compile_options(arqulators-zip PRIVATE -O2)
set_target_properties(arqulators-zip PROPERTIES POSITION_INDEPENDENT_CODE ON)

# A cue sheet's compressed audio tracks (disc/discaudio.h): Ogg Vorbis (stb_vorbis) and MP3 (dr_mp3) from
# deps/audio, FLAC with libchdr's dr_flac, decoded as they're read.
add_library(arqulators-discaudio STATIC EXCLUDE_FROM_ALL disc/discaudio.c deps/audio/decoders.c)
target_include_directories(arqulators-discaudio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/disc)
target_link_libraries(arqulators-discaudio PUBLIC chdr-static m)
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/deps/audio/decoders.c PROPERTIES COMPILE_OPTIONS -w)
target_compile_options(arqulators-discaudio PRIVATE -O2)
set_target_properties(arqulators-discaudio PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Compact discs (disc/): the images arqPSX and arqSAT read, their tables of contents and subchannel
# (disc.h), and discs in a .zip or .7z read in place or unpacked (archive.h).
add_library(arqulators-disc STATIC EXCLUDE_FROM_ALL disc/disc.c disc/archive.c disc/unpack.c deps/lz4/lz4.c)
target_include_directories(arqulators-disc PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/disc
	PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/deps/libchdr/deps/miniz-3.1.1 ${CMAKE_CURRENT_SOURCE_DIR}/deps/lz4
	${CMAKE_CURRENT_SOURCE_DIR}/deps/7zip)
target_link_libraries(arqulators-disc PUBLIC arqulators-zip arqulators-discaudio chdr-static miniz arqulators-archive Threads::Threads m)
target_compile_options(arqulators-disc PRIVATE -O2)
set_target_properties(arqulators-disc PROPERTIES POSITION_INDEPENDENT_CODE ON)

# A CD-ROM drive on an ATA bus (io/atapi), over a disc of disc/: a library, whose state is the machine's.
add_library(arqulators-atapi STATIC EXCLUDE_FROM_ALL io/atapi/atapi.c)
target_include_directories(arqulators-atapi PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/io/atapi)
target_link_libraries(arqulators-atapi PUBLIC arqulators-disc)
set_target_properties(arqulators-atapi PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(arqulators-atapi PRIVATE -O2 -Wall -Wextra)

# arqGB, the Game Boy and Game Boy Color: arqGBA's, and the Super Game Boy's in arqSNES.
file(GLOB ARQULATORS_GB_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/gb/*.c ${CMAKE_CURRENT_SOURCE_DIR}/gb/x64/*.c ${CMAKE_CURRENT_SOURCE_DIR}/gb/a64/*.c ${CMAKE_CURRENT_SOURCE_DIR}/gb/a32/*.c
	${CMAKE_CURRENT_SOURCE_DIR}/gb/ops/*.c)
add_library(arqulators-gb STATIC EXCLUDE_FROM_ALL ${ARQULATORS_GB_SOURCES})
target_include_directories(arqulators-gb PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/gb)
target_include_directories(arqulators-gb PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/emit)
target_link_libraries(arqulators-gb PRIVATE arqulators-common)
target_compile_options(arqulators-gb PRIVATE -O3)
set_target_properties(arqulators-gb PROPERTIES POSITION_INDEPENDENT_CODE ON)
include(CheckIPOSupported)
check_ipo_supported(RESULT ARQULATORS_IPO OUTPUT ARQULATORS_IPO_WHY LANGUAGES C)
if(ARQULATORS_IPO)
	set_property(TARGET arqulators-gb PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

# retrorun and lrshot (tools/), which run any libretro core headless for an emulator's checks and
# comparisons, and optcheck, which checks a core's options against docs/OPTIONS.md, built beside its
# own programs (in its build folder) when it asks for them with ARQULATORS_TOOLS.
add_executable(retrorun EXCLUDE_FROM_ALL tools/retrorun.c)
add_executable(lrshot EXCLUDE_FROM_ALL tools/lrshot.c)
add_executable(optcheck EXCLUDE_FROM_ALL tools/optcheck.c)
foreach(tool retrorun lrshot optcheck)
	target_include_directories(${tool} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/libretro)
	target_link_libraries(${tool} PRIVATE ${CMAKE_DL_LIBS} m)
	target_compile_options(${tool} PRIVATE -Wno-unused-parameter)
	set_target_properties(${tool} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
if(ARQULATORS_TOOLS OR NOT ARQULATORS_PARENT)
	add_custom_target(arqulators-tools ALL DEPENDS retrorun lrshot optcheck)
endif()

# Vulkan for renderers: arqulators-vulkan carries Vulkan's and libretro's headers, and glslang compiles
# the shaders through arqulators_spirv() or arqulators_glslang() (cmake/vulkan.cmake). Also gfx, the
# graphics layer the renderers and the app draw with, built by arqulators_gfx() (cmake/gfx.cmake).
include(cmake/gfx.cmake)

# The standalone app, for an emulator to build with arqulators_app() (app/app.cmake).
include(app/app.cmake)

# Arqulators' own tests, built only when Arqulators is built by itself. Run them with ctest after the build.
if(NOT ARQULATORS_PARENT)
	enable_testing()
	add_subdirectory(tests)
endif()
