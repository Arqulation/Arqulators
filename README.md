# Arqulators

Code shared by the Arqulation emulators: arqATR, arqCLSC, arqDC, arqGBA, arqGEN, arqJAG, arqMDL, arqMOS,
arqN64, arqNDS, arqNEO, arqNES, arqPSX, arqSAT and arqSNES.

An emulator is done once it has a release under its arq name. On 2026-12-09 three are: arqGBA,
arqNES and arqATR. Next come arqN64's and arqPSX's first releases under the arq name, then arqMOS,
arqGEN and arqSNES, then arqSAT, arqJAG and arqNDS. arqCLSC, arqDC, arqMDL and arqNEO are just
starting.

| Emulator | Systems | Latest release |
|---|---|---|
| arqGBA | Game Boy Advance, Game Boy, Game Boy Color, Mega Duck | 2.3, 2026-12-08 |
| arqNES | NES and Famicom, Famicom Disk System, VS. System, PlayChoice-10 | 1.6, 2026-12-07 |
| arqATR | Atari 2600, 5200, 7800, Lynx, 400/800/XL/XE | 1.0, 2026-12-09 |
| arqN64 | Nintendo 64, 64DD | armN64 1.5, 2026-11-29 |
| arqPSX | PlayStation | armPSX 1.1, 2026-12-01 |
| arqSNES | Super NES, Satellaview, Sufami Turbo, Super Game Boy | armSNES 1.1, 2026-11-23 |
| arqMOS | Supervision, Gamate, CreatiVision | Nightly builds |
| arqGEN | SG-1000, Master System, Game Gear, Mega Drive, Mega CD, 32X, Pico | Nightly builds |
| arqSAT | Saturn | Nightly builds |
| arqJAG | Jaguar, Jaguar CD | Nightly builds |
| arqNDS | Nintendo DS, DSi | Nightly builds |
| arqCLSC | Intellivision | Nightly builds |
| arqDC | Dreamcast, NAOMI, NAOMI 2, Atomiswave | None yet |
| arqMDL | Sega Model 1, then Models 2 and 3 | None yet |
| arqNEO | Neo Geo MVS and AES, then the Neo Geo CD | None yet |

`docs/STRUCTURE.md` says what goes here and what stays in an emulator, how a shared chip is written,
the modes, how hardware behaviour is decided, and how shared code is changed. `docs/OPTIONS.md` is the
layout every core's options follow, in RetroArch and in the app alike.

- `emit/a64`, `emit/x64`, `emit/a32`: header-only AArch64, x86-64 and ARMv7 code generators for the
  recompilers (the ARMv7 one also for ARMv6, the 3DS's). `emit/a64emit.h` is another AArch64 generator,
  counted in instructions, that arqSAT's and arqGEN's SH-2 recompilers are written in, and
  `emit/x64a64.h` its operations as x86-64 code, so those recompilers run on x86-64 as they are.
- `common/crc32.h`: the CRC-32 (zip's, PNG's and the game databases'), header-only; `common/sha256.h`:
  SHA-256, for knowing a dump by its hash (arqGEN, arqSNES), header-only; `common/md5.h`: MD5, for tables
  keyed by it (arqATR, arqSAT), header-only; `common/funopen64.h`: Android's `funopen64` on macOS and iOS.
- `gb/`: arqGB, arqGBA's Game Boy and Game Boy Color core, which arqSNES's Super Game Boy runs too
  (`arqulators-gb`).
- `cpu/arm`: the ARM7TDMI's exact interpreter and decoder, from arqGBA, with the ARM946E-S's ARMv5TE and the
  ARM60's ARMv3 as switches (`arqulators-arm`): include files the
  emulator builds with its bus defined as macros, so the bus is inlined (`arm.h` lists the CPU's state and
  the include files, `arm-step.inc` the bus macros).
- `cpu/m68k`: the Motorola 68000, from arqGEN, a port of ares's (`arqulators-m68k`), for arqGEN's Mega
  Drive and Mega CD: `m68k.h` has its registers and `m68k.inc` its instructions,
  which the emulator includes with its bus and clock defined as macros (`m68k.inc` lists them, and the
  optional ones: a program fetch of its own, its interrupt acknowledge cycle, address errors).
  `m68k-ops.inc` and `m68k-fast.inc` are made from ares's source by `tools/m68kgen.py` and
  `tools/m68kfast.py`.
- `cpu/m6502`: the 6502 family, from arqATR (`arqulators-m6502`), for arqMOS's CreatiVision (arqATR has
  its own copy until it moves here): one bus access a cycle, checked cycle by cycle against Tom Harte's
  SingleStepTests in arqATR. `m6502.h` has its registers and `m6502.inc` its instructions, which the
  emulator includes with its bus defined as macros, as the NMOS chip with its undocumented opcodes or
  one of three 65C02s.
- `cpu/mcs48`: Intel's MCS-48 family, the 8048 and its kin (`arqulators-mcs48`), written from Intel's
  manuals for arqCLSC's Odyssey2 and Videopac: `mcs48.h` has its registers and `mcs48.inc` its
  instructions, which the emulator includes with its program memory, ports, BUS, test pins, INT and
  8243 expander defined as macros (`mcs48.inc` lists them), with 64, 128 or 256 bytes of RAM
  (`MCS48_RAM_MASK`). Checked against the manual's instruction set in `tests/mcs48test.c`.
- `cpu/z80`: the Zilog Z80, from arqGEN, a port of ares's (`arqulators-z80`), for arqGEN's Mega Drive,
  Master System and SG-1000 and arqMDL's Model 1 I/O board: `z80.h` has its registers and `z80.inc` its
  instructions, which the emulator includes with its bus and clock defined as macros (`z80.inc` lists
  them). `z80-ops.inc` is made from ares's source by `tools/z80gen.py`. `r800.h` makes it ASCII's R800, the MSX turbo R's,
  with that one's cycles as measured on a turbo R.
- `cpu/w65816`: the WDC 65C816, from arqSNES, a port of ares's (`arqulators-w65816`), for arqMOS's Apple
  IIGS (arqSNES has its own copy until it moves here): `w65816.h` has its registers and `w65816.inc` its
  instructions, which the emulator includes with its bus and clock defined as macros (`w65816.inc` lists
  them).
- `cpu/x86`: Intel's 8086 and 8088 (`arqulators-x86`), for arqDOS, from Intel's manual and recordings of the chips: their
  bus and prefetch queue run clock by clock. Each machine includes `x86.inc` with its bus.
- `cpu/v30`: the NEC V30MZ, a port of ares's (`arqulators-v30`), for arqPCKT's WonderSwans: `v30.h` has
  its registers and `v30.inc` its instructions, which the emulator includes with its bus, its widths and
  speeds, and its clock defined as macros (`v30.inc` lists them). It does as ares's does but where NEC's
  manual or a test that passes on the chip shows otherwise (`v30.inc` lists where): the clocks are
  checked against NEC's manual, the repeats' against FluBBa's WSTimingTest too, the interrupt rules
  against the WSdev wiki, and the flags the manual leaves undefined against FluBBa's WSCpuTest
  (`tests/v30test.c`).
- `cpu/v810`: NEC's V810, from arqPCE's PC-FX (`arqulators-v810`), written from NEC's manual: `v810.h` has its
  registers, `v810.inc` its instructions, which the emulator includes with its bus defined as macros, and
  `v810jit.inc` a recompiler for AArch64, ARMv7 and x86-64 that does the same to the clock, which it includes in one
  file with its memory's layout defined too. `docs/V810.md` says what an emulator supplies. Checked against the manual
  in `tests/v810test.c`, and the recompiler against the instructions in `tests/v810jittest.c`.
- `cpu/v60`: NEC's V60 and V70, from arqMDL, a port of MAME's (`arqulators-v60`), for arqCADE's System 32
  (arqMDL's Model 1 has its own copy until it moves here): `v60.h` has their registers and `v60.inc` their
  instructions, which the emulator includes with its bus defined as macros (`v60.inc` lists them). Every
  instruction takes 8 clocks, as in MAME.
- `cpu/nec`: NEC's V20, V30 and V33, and the V25 and V35 (`arqulators-nec`), a port of MAME's, for arcade boards: `nec.h` has their
  state and `nec.inc` their instructions, register banks, timers, DMA and interrupts, which the emulator
  includes with its bus, its ports and, for a V25S or V35S, its opcodes' key defined as macros (`nec.inc`
  lists them, and where it differs from MAME). Checked beside `cpu/v30` on the instructions both have, in `tests/necfuzz.c`.
- `cpu/m6809`: Motorola's 6809 and 6809E, from arqCLSC's Vectrex (`arqulators-m6809`), for arqCADE's boards
  (arqCLSC has its own copy until it moves here), written from Motorola's manuals: `m6809.h` has its
  registers and `m6809.inc` its instructions, which the emulator includes with its bus and its interrupt
  lines defined as macros (`m6809.inc` lists them). Checked against the manuals' tables in
  `tests/m6809test.c`.
- `cpu/m68020`: Motorola's MC68EC020 (`arqulators-m68020`), for arcade boards and, later, arqAMI: `m68020.h` has its registers
  and `m68020.inc` its instructions, addressing modes, exceptions and interrupts, which the emulator includes with its bus and
  clock defined as macros (`m68020.inc` lists them). Written from Motorola's manuals, with what they leave undefined as in MAME's.
  Its clocks are the manual's cache case, checked in `tests/m68020test.c`; its instructions are checked beside MAME's in
  `tests/m68020lock.c`, when a MAME source tree is given, which also says where the two differ and why.
- `cpu/upd7810`: NEC's uPD7810 family (`arqulators-upd7810`: the 7810, 7811, 78C10 and 78C11), after MAME's, for
  arcade boards (Taito's C-Chip has one): `upd7810.h` has its state and `upd7810.inc` its instructions, timers,
  serial channel, converter and interrupts, which the emulator includes with its bus and its ports defined as
  macros (`upd7810.inc` lists them, and where it differs from MAME). Checked beside MAME's own in
  `tests/upd7810lock.cpp`, when a MAME source tree is given.
- `snd/sn76489`: the SN76489 sound chip, from arqGEN, a port of ares's (`arqulators-sn76489`), for
  arqMOS's CreatiVision (arqGEN's SG-1000 has its own copy until it moves here): as the PSG in Sega's
  VDPs, or as Texas Instruments' own SN76489A (`SN76489_TI`), whose noise register and longest
  period differ.
- `snd/opn`: the FM part of Yamaha's OPN family, from arqGEN, a port of ares's YM2612 (`arqulators-opn`),
  for arqMDL's Model 1 sound board (arqGEN has its own copy until it moves here): as the YM2612, or as
  the YM3438 (`OPN_YM3438`), whose DAC has no crossover distortion; `OPN_CHANNELS` and `OPN_DAC` leave
  out the channels and the DAC a chip lacks.
- `snd/opna`: Yamaha's YM2608 (`arqulators-opna`) on `snd/opn`'s FM part, for arqZ80's PC-88, from arqCADE: its drums, its
  samples and their memory, after ymfm's, beside which `tests/opnalockstep.cpp` runs it. A library; the PSG's registers are
  passed on to the emulator, which has one (`snd/ay8910`).
- `snd/opnb`: Yamaha's YM2610 and YM2610B (`arqulators-opnb`) on `snd/opn`'s FM part, from arqCADE: its seven channels of samples and
  its timers. The PSG is the emulator's to run (`snd/ay8910`).
- `cpu/mn10200`, `snd/zsg2` and `snd/tms57002`: Panasonic's MN10200 (`arqulators-mn10200`), and Zoom's ZSG-2 and Texas Instruments'
  TMS57002 (`arqulators-zoom`), the parts of Taito's Zoom sound boards, for arqPSX, adapted from MAME's.
- `cpu/adsp21xx`: Analog Devices' ADSP-2105 and 2181 signal processors (`arqulators-adsp21xx`), from arqCADE, with the 2181's interrupts,
  ports, overlays and instructions added by its manual, for arqPSX. The board does the serial ports, the timer and the byte memory's DMA.
- `snd/ymf271` and `snd/ymz280b`: Yamaha's YMF271 (`arqulators-ymf271`), FM voices and samples, and YMZ280B (`arqulators-ymz280b`), eight
  channels of samples, from arqCADE, after MAME's. The machine hands them the time and gets their samples.
- `snd/k054539`: Konami's 054539 (`arqulators-k054539`), eight voices of samples with an echo, from arqCADE, after MAME's. The machine hands
  it the time and gets its samples.
- `snd/opll`: Yamaha's OPLL (`arqulators-opll`), for arqGEN's Master System and arqNES's VRC7 and karaoke
  boards: as the YM2413, or with six voices and its own instruments as the VRC7's (`OPLL_VOICES`,
  `OPLL_ROM`). `opll.h` has its state and `opll.inc` its steps, which the emulator includes with the
  variant defined as macros. Made from emu2413, with the YM2413's instruments from a dump of its ROM and
  the 9-bit output from ares's YM2413, and both corrected where Yamaha's manual or measurements of the
  chip differ (`opll.inc` lists where, and what is still open). Checked against the manual's tables in
  `tests/oplltest.c`.
- `snd/opl`: Yamaha's OPL (`arqulators-opl`), for the MSX-AUDIO cartridges of arqMSX: the Y8950, with its ADPCM,
  timers and memory, or without those as a YM3526. `opl.h` has its state and `opl.inc` its steps, which the
  emulator includes with its prefix and its memory defined. Written from Yamaha's manual, and what others measured
  where that differs (`opl.inc` lists where). Checked against the manual's tables in `tests/opltest.c`.
- `snd/opm`: Yamaha's OPM, the YM2151, with the YM3012 DAC it plays through (`arqulators-opm`), a C port of
  Aaron Giles' ymfm (BSD-3-Clause), for arcade boards: `opm.h` has its state and `opm.inc` its steps, which
  the emulator includes with its prefix defined, and hooks for the IRQ line and the CT pins if it wants
  them. It runs by the chip's clocks and makes its samples in blocks. A machine can leave it behind: the
  status, the IRQ line and the time to the next interrupt are read ahead of it, and only a write needs it
  brought up to date. `opm.inc` lists how the timers count, and what ymfm does that isn't known of the
  chip. Checked in `tests/opmtest.c`, and bit for bit against ymfm in `tests/opmlockstep.c` when it's
  given (`ARQULATORS_YMFM`).
- `snd/msm6295`: Oki's MSM6295 (`arqulators-msm6295`), four voices of ADPCM from a sample ROM, a port of
  MAME's, for arcade boards: `msm6295.h` has its state and `msm6295.inc` its steps, which the emulator
  includes with its sample ROM defined as a macro, so that a board can bank it. It makes the chip's own
  samples, n at a time, one every 132 or 165 clocks as its pin 7 says, in steps of its 12-bit DAC, or in
  32nds of those with the volume's fraction kept (`MSM6295_FINE`); `msm6295.inc` says how they match
  MAME's levels. Checked in `tests/msm6295test.c`, and sample for sample against MAME's own when its
  source is given (`-DARQULATORS_MAME=path/to/mame`, `tests/mame`).
- `cpu/h8`: Hitachi's H8/300H (`arqulators-h8`) as two of its chips, the H8/3007 and the H8/3002, with their memory,
  ports, timers, serial lines, interrupts and watchdog, from arqCADE, adapted from MAME's. A library; the board keeps
  its state and gives it its bus. `mkh8.py` writes `h8.inc`, the instructions, out of MAME's list of them.
- `cpu/m37702`: Mitsubishi's M37702 (`arqulators-m37702`), which Namco's boards have as the C69, C70, C75 and
  C76 for the switches and the sound, with its RAM, ports, timers and converter, from arqCADE, adapted from
  MAME's M37710. The emulator includes `m37702.inc` in a file of its own and gives it its memory as page tables.
  `tests/mame/m37710` holds it against MAME's, an instruction at a time from random states.
- `snd/c352`: Namco's C352 (`arqulators-c352`), 32 voices of samples on four outputs, from arqCADE, adapted from
  MAME's. The emulator includes `c352.inc` in a file of its own and says where a sample goes.
- `snd/multipcm`: Sega's MultiPCM, the 315-5560, from arqMDL, after MAME's (`arqulators-multipcm`), for
  arqCADE's Multi 32 (arqMDL's Model 1 has its own copy until it moves here): 28 voices of 8- and 12-bit
  samples. `multipcm.h` has its state and its functions, and the sample ROM is given as a part that stays
  and one or two banks.
- `snd/opl4`: Yamaha's OPL4 (`arqulators-opl4`), for the Moonsound cartridge of arqMSX and the arcade boards of arqCADE:
  the YMF278B, 24 voices of samples from a ROM and a RAM, and the YMF262 (OPL3) in it. A library rather than
  steps to include; the emulator keeps its state and gives it the time and its memory. After ymfm, corrected
  by the chip's Application Manual, against which `tests/opl4test.c` checks it.
- `snd/gm`: a General MIDI synthesizer (`arqulators-gm`), from arqDOS: 64 voices of a SoundFont 2 file the player brings, with
  the format's own modulators and GS's reset and drum parts; no chorus, nor modulators from the file. It takes a MIDI
  cable's bytes and gives samples at 48 kHz, and its state is flat. `tests/gmtest.c` checks it with a font of its own.
- `snd/mt32`: Roland's MT-32 and CM-32L (`arqulators-mt32`), from arqDOS: a port to C of Munt's mt32emu, its 16-bit model of the
  LA32 with the reverb and the output's filter. It needs the machine's two ROMs, which the player brings. It takes a MIDI cable's
  bytes and gives samples at 48 kHz, and its state is flat. What it plays was compared with Munt's, sample for sample;
  `tests/mt32test.c` checks it with ROMs of its own.
- `snd/qsound`: Capcom's QSound, the DL-1425 (`arqulators-qsound`), a port of MAME's high-level emulation of
  its DSP's program, for arcade boards: sixteen voices of samples and three of ADPCM placed in stereo, with
  its echo, filters and delays. `qsound.h` has its state and `qsound.inc` its steps, which the emulator
  includes with its sample ROM and the DSP's program ROM (`dl-1425.bin`, which isn't here) defined as macros.
  It makes the chip's own samples, 24,038 pairs a second, n at a time, the same as MAME's to the bit.
  Checked in `tests/qsoundtest.c` on ROMs the test makes, and against MAME's own as the MSM6295 is.
- `io/m6522`: the 6522 VIA (`arqulators-m6522`), its ports, timers, shift register, control lines and
  interrupts, from Rockwell's data sheet, for arqCLSC's Vectrex. Each machine includes `m6522.inc` with its
  pins defined as macros; it runs a cycle at a time or many at once. arqCLSC has its own copy until it moves here.
- `snd/ay8910`: General Instrument's AY-3-8910 family of PSGs (`arqulators-ay8910`), written from GI's
  data sheet for arqCLSC's Intellivision: as the AY-3-8910, 8912 or 8913, or as the AY-3-8914
  (`AY8910_8914`), with its own register map and its envelope at full, half or quarter strength. It
  steps one step at a time, or in runs that leave the levels of the channels heard as they are (`Skip`),
  for a machine that adds up its output a run at a time. arqMOS's Gamate has its own copy until it moves
  here.
- `snd/scc`: Konami's SCC and SCC-I, the K051649 and K052539 (`arqulators-scc`), for arqMSX's cartridges: five channels of 32-byte
  waves. `scc.h` has its state and `scc.inc` its steps, which the emulator includes with its prefix defined.
  It gives the exact sum of its output over any stretch of its clock, so the machine picks its own sample
  rate. Checked against a clock at a time in `tests/scctest.c`.
- `snd/sp0256`: General Instrument's SP0256 speech processor (`arqulators-sp0256`), for arqCLSC's
  Intellivoice (the SP0256-012) and the Odyssey2's The Voice: `sp0256.h` has its state and `sp0256.inc`
  its steps, which the emulator includes with its speech memory defined as a macro (`sp0256.inc` lists
  the macros), with the SPB640 speech buffer and its FIFO in front, as in the Intellivoice, or without
  (`SP0256_SPB640`). From GI's data sheet and the notes from Joe Zbiciak and Frank Palazzolo's reverse
  engineering, with MAME's behaviour where the notes stop; `sp0256.inc` ends with where they disagree.
  It makes the chip's own samples, 10,000 a second, n at a time, quickly while it's silent. Checked in
  `tests/sp0256test.c`, against the SP0256-012's and SP0256A-AL2's ROMs when they're given.
- `snd/scsp`: Sega's SCSP (the YMF292) with its DSP, timers, DMA and MIDI ports (`arqulators-scsp`), from
  arqSAT, a C port of Mednafen's (GPL-2.0-or-later), for arqMDL's Model 2 boards: one sample at a time,
  with hooks for its interrupts and the bytes its MIDI port sends. arqSAT keeps its own copy, tied to its
  68000's timing and threads, until this one is measured as fast there.
- `vdp/sst1`: 3Dfx's SST-1, the Voodoo Graphics (`arqulators-sst1`), for arqDOS: a library written from its specification, with one TREX,
  2 MB for the picture and 2 MB for textures. Its test has the pipeline a second time, a pixel at a time, and compares the two.
- `vdp/v9990`: Yamaha's V9990 (`arqulators-v9990`), of the Graphics9000 cartridge, for arqMSX: a library written from its
  manuals, with all its modes, its sprites and cursors, its commands and its interrupts. How long commands take is
  estimated. `tests/v9990test.c` checks each mode and command against the manuals worked out plainly.
- `vdp/v9938`: the V9938 and V9958, the MSX2's and MSX2+'s video chips (`arqulators-v9938`), for arqMSX: begun from ares's, with
  the modes, memory slots and command timing from the chip's manuals and measurements. Drawn as the beam
  reaches it, half a dot at a time.
- `tape`: cassette images (`arqulators-tape`), written from the TZX 1.20 specification and the MSX Technical
  Data Book: .tap, .tzx, .cdt, .tsx, .cas, .wav and Acorn's .uef files as the pulses a computer's tape input hears, or a block's bytes
  at once. Commodore's .tap files (the C64's, VIC-20's and C16's) too, by their published description, in clocks of
  the computer they're for, and NEC's .t88 and .cmt (the PC-8801's) as the bytes their serial chip hears. `record.h` records such a
  computer's bytes as a .t88, and `libretro/tapes.h` offers a blank tape for it and keeps it in the save folder.
- `vdp/tms9918`: the TMS9918A and TMS9929A video chips, from arqGEN's SG-1000, a port of ares's
  (`arqulators-tms9918`), for arqMOS's CreatiVision: drawn a dot at a time into the emulator's picture,
  with 262 lines a frame or the TMS9929A's 313.
- `io/intel`: Intel's 8237A DMA controller, 8253 and 8254 timers, 8255A ports (mode 0) and 8259A interrupt controller
  (`arqulators-intelio`), from their data sheets, for arqDOS.
- `io/ata`: a hard disk on an ATA bus, out of a CHD (`arqulators-ata`), from arqCADE, after MAME's, for arqPSX's Sony ZN boards. What a
  machine writes to it is kept beside the file, not in it.
- `io/z80`: the Z80's CTC and DMA (`arqulators-z80io`), from arqCADE, which has them after MAME's: the DMA moves a
  block at once for its arcade boards, or a byte at a time, with searches and interrupts, for arqZ80's Sharp X1 turbo.
- `vdp/mc6845`: the 6845 CRT controller and its makes (`arqulators-mc6845`), for arqZ80's Amstrad CPC: its
  counters a character at a time, inlined, and interlace as each make does it. No skew or light pen yet.
- `vdp/upd7220`: NEC's uPD7220A graphics display controller (`arqulators-upd7220`), from its manuals, for arqDOS's
  PC-98: commands, syncs and figure drawing, with the memory and the picture left to the machine. No DMA or light pen.
- `disc/`: compact discs, for arqGEN, arqPSX and arqSAT (`arqulators-disc`). `disc.h` reads .cue/.bin (with
  WAV, Ogg Vorbis, FLAC or MP3 tracks, and REM LOOP points), .ccd/.img (and .sub), .iso, .mds, .ecm, .chd and
  a PlayStation .pbp, .m3u lists of them, their tables of contents and their subchannel, each track's layout
  for an emulator with its own model of the disc (arqGEN), with the PlayStation's own handling (Mode 1 read as
  Mode 2 Form 1, a LibCrypt .sbi, a .ppf) for arqPSX. `archive.h` opens a disc in a .zip or .7z one of four
  ways: read in place (`inplace.c`, through points kept every 2 MiB), or unpacked into RAM, into RAM
  LZ4-compressed, or to storage (`unpack.c`). `inplace.c` alone is `arqulators-zip`, for other files a game
  brings in its zip (arqSNES's MSU-1 tracks). `discaudio.h` decodes the compressed audio tracks as they're
  read (`arqulators-discaudio`).
- `libretro/`: libretro.h and what a libretro core needs beside its emulator: core options for new
  and old frontends (`options`), soft patches beside the game (`patch`, IPS/UPS/BPS), worker
  threads (`workers`), stick calibration (`stick`), which learns how far a stick reaches all the
  way round and evens it out to a circle, files read whole or from the system folder and a game that
  didn't load reported (`files`), an on-screen keyboard and a computer's keys on the pad (`osk`, `keys`),
  and the NTSC and PAL composite and S-Video filter arqGEN and arqSNES
  draw with (`composite`), and what the emulators' old arm names left (`migrate`): the first time an
  emulator runs by its new name, RetroArch's armGBA options, overrides and remaps, the saves and
  states it sorted into armGBA folders, the core's own armGBA files in the system and save folders,
  and the app's ~/.config/armgba and ~/.local/share/armgba are copied to the new names, the options'
  armgba_ keys given arq_gba_ ones. The old files stay, and nothing already there is written over.
  `link.T` keeps a core's exports to `retro_*`. `arqulators-archive` is
  RetroArch's archive reading (libretro-common and the 7z decoder), for games in a .zip or .7z.
- `tools/`: `retrorun` and `lrshot`, which run any libretro core headless and save its pictures (lrshot
  also on OpenGL ES, for cores that draw on the GPU), for an emulator's checks and comparisons, and
  `optcheck`, which checks a core's options against `docs/OPTIONS.md`. An emulator that sets
  `ARQULATORS_TOOLS` gets them in its build folder.
- `app/`: the standalone app, a libretro core linked into an SDL2 program, with menus, save states,
  rewind, netplay (with other copies of the app, or with RetroArch running the same core: see
  `docs/NETPLAY-RETROARCH.md`), cheats, achievements, on-screen controls, controller bindings to
  buttons or stick directions (each with an alternate), and core options and controls kept for one
  game. An emulator names it and its systems in an `app.cmake` (with its controller defaults,
  `APP_PAD` and `APP_PAD_ALT`, if they differ) and adds what only it needs through hooks
  (`app-hooks.h`).
  Each emulator has its own accent color (`APP_ACCENT`), which its icons' "ARQ" is drawn in too:
  arqGBA Blue, arqSNES Purple, arqNES Red, arqN64 Green, arqPSX Gray, arqSAT Brown, arqGEN Cyan,
  arqATR Yellow, arqJAG Orange, arqMOS Hot Pink, arqMDL Magenta, arqCLSC Tan, arqNDS White and
  arqPLUG Mustard
  (Lime, arqMDL's before, stays for a setting saved by its number).
- `package/`: the build recipes for the AppImages (x86-64 and 64-bit ARM) and the Android APK. They
  read the emulator's `app.cmake`, so every emulator's builds are made the same way, with the license files
  it lists in `APP_LICENSES` (paths from its folder) inside each download. `package/cores`
  builds the libretro cores for both, on Debian 11. `package/toolchain` runs any build in that container
  and copies its ARM compilers out for local use: see [docs/BUILDING.md](docs/BUILDING.md).
- `floppy/`: floppy disk images (`arqulators-floppy`), for any core with a disk drive: .ipf (written from its
  published description), .adf, .st, .dmk, the Spectrum's .trd and .scl, Japanese computers' .d88, Acorn's .ssd, .dsd and .fsd, and .dsk (sectors alone, or the Amstrad CPC's standard and extended) as the
  cells a drive's head reads, with weak cells and each cell's timing. `disk.h` opens them all by their contents.
  What a machine writes is kept apart from the image.
  `i8271.h` is Intel's 8271 controller, `upd765.h` NEC's uPD765 and `wd179x.h` Western Digital's (FD1793, WD2793, WD1770, WD1772, WD1773),
  which read and write them. `libretro/disks.h` gives a core playlists, disk control and the file of what was written.
- `gfx/`: gfx, what the renderers and the app draw with (`gfx.h`): one C interface over the GPU's API,
  as Ryubing's renderers sit on its GAL. Vulkan's backend is `gfx/vk`: devices of its own or a libretro
  frontend's (`gfx-vulkan.h`), memory from AMD's Vulkan Memory Allocator, and pipelines made once for
  each state, fewer where the GPU has extended dynamic state. GL's is `gfx/gl` (`gfx-gl.h`): GLES 3.0 or
  GL 3.3 core and up, on a context its caller made, running the same shaders as GLSL. Made by
  `arqulators_gfx()` (`cmake/gfx.cmake`); `tests/gfx` draws with it on the machine's Vulkan and GL, and
  `gfx-alloc-bench` there times VMA against allocations of gfx's own on the device it runs on.
- `cmake/vulkan.cmake`: what a Vulkan renderer builds with. `arqulators-vulkan` has Vulkan's headers
  (`deps/vulkan`) and libretro's Vulkan interface (`libretro/vulkan/libretro_vulkan.h`).
  `arqulators_spirv()` (`cmake/spirv.cmake`) compiles shaders to SPIR-V as the core builds, by
  `tools/spirv`, into headers the renderer includes, with each shader's GLSL for gfx's GL backend beside
  it (by SPIRV-Cross). `arqulators_glslang()` (`cmake/glslang.cmake`)
  makes `arqulators-glslang`, glslang for a core that compiles shaders as it runs.
- `deps/`: libretro-common, the LZMA SDK's decoder and rcheevos, as RetroArch carries them (see its README),
  zlib 1.3.2 (`deps/zlib`, built static with `ARQULATORS_STATIC_ZLIB` for builds without a system zlib),
  libchdr (`deps/libchdr`, with its zstd, LZMA and miniz) for CHDs, LZ4 (`deps/lz4`) for compressed RAM,
  stb_vorbis and dr_mp3 (`deps/audio`) for compressed audio tracks, glslang 16.5.0 (`deps/glslang`, its
  README), Vulkan's headers 1.4.359 (`deps/vulkan`), AMD's Vulkan Memory Allocator 3.5.0 (`deps/vma`) and
  SPIRV-Cross's GLSL backend (`deps/SPIRV-Cross`, a build tool's only).
- `tests/`: Arqulators' own tests, built when it's built by itself (`cmake -B build`, then `ctest`
  in `build`).

An emulator takes it as a submodule and adds it with `add_subdirectory`:

```cmake
add_subdirectory(arqulators)
target_link_libraries(cpu PRIVATE arqulators-emit arqulators-common)
target_link_libraries(core_libretro PRIVATE arqulators-libretro)
target_link_options(core_libretro PRIVATE -Wl,--version-script=${ARQULATORS_LINK_SCRIPT})
```

Its other libraries (`arqulators-gb`, `arqulators-disc`, `arqulators-archive`, zlib's `ZLIB::ZLIB`,
libchdr's `chdr-static`) are built only for an emulator that links them. An emulator links `ZLIB::ZLIB`
for zlib, not `z`: the system's zlib, or with `-DARQULATORS_STATIC_ZLIB=ON` the one in `deps/zlib`, built
static.

The app is added from the emulator's own CMakeLists.txt, with its core's sources and its hooks:

```cmake
option(EMU_APP "Build the standalone app" OFF)
if(EMU_APP)
	arqulators_app(emu-app DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
		SOURCES ${LIBRETRO_SOURCES} app/hooks.c INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/libretro LIBS emu)
endif()
```

A core whose discs `disc/` reads adds `arqulators/app/hooks/cdreader.c` to those sources and names its
`appDiscReader` as its hooks' `cheevosCdreader`, so that a disc is hashed for its achievements in every
format the core opens.

A GL core's frames stay on the GPU when the SDL renderer supports shared GL textures (under gfx's
drivers, gfx draws them itself). A Vulkan core's frames on SDL's renderer are read back to the CPU;
large uncached downloads use two slots. Screenshots and state thumbnails download on demand, and
recording uses immediate downloads to preserve frame order. RetroArch uses its existing interface.

For reproducible timing, `--benchmark FRAMES CSV game` runs every frame without pacing and
writes run/presentation times and image dimensions. `--benchmark-paced` keeps normal pacing.

Its AppImages are built from the emulator's folder with `arqulators/package/appimage/build.sh`, then
`package.sh` beside it, and its APK with `arqulators/package/android/build.sh`.

Each night an emulator's `nightly.yml` calls `.github/workflows/nightly.yml` here, which builds its
cores (`package/cores/build.sh`) and app, if main has changed, and puts them on the emulator's
`nightly` pre-release, replacing the last night's.

On a pull request, an emulator's `check.yml` calls `.github/workflows/check.yml` here: the added lines
are tidy (`package/check/format.sh <base-commit>`, run by hand in the emulator's folder), the cores
build as the nightly's do, the tests pass, and each core loads on x86-64 and 64-bit ARM
(`package/check/load.py <core.so> <core.info>`). `package/check/add.sh <emulator folder>...` writes the
`check.yml` of each that has a v1.0 release, and commits nothing. `test-format.sh`, `test-load.sh` and
`test-add.sh` beside them test the three scripts.

A Vulkan renderer takes `cmake/vulkan.cmake`, which needs nothing else of Arqulators (so not zlib):

```cmake
include(arqulators/cmake/vulkan.cmake)
target_link_libraries(renderer PRIVATE arqulators-vulkan)
arqulators_spirv(renderer shaders/blit.vert shaders/blit.frag)    # #include "blit.frag.h"
# and for shaders compiled as the core runs:
enable_language(CXX)
arqulators_glslang()
target_link_libraries(renderer PRIVATE arqulators-glslang)
```

`arqulators-spirv` is built for the machine building: in the same build when it's for that machine and
has C++, otherwise as a build of its own with the machine's compilers (`tools/spirv`), or not at all
when `ARQULATORS_SPIRV_TOOL` names one.

Licensed under the GNU General Public License, version 2 or (at your option) any later version (`LICENSE`),
with the parts of `gb/` that follow SameBoy under its Expat license too (`LICENSES/SameBoy.txt`) and
`cpu/m68k`, `cpu/v30`, `cpu/w65816`, `snd/opn`, `snd/sn76489` and `vdp/tms9918`, ported from ares, under ares's ISC license too (`LICENSES/ISC-ares.txt`), `snd/opll`, made from emu2413 (MIT, `LICENSES/MIT-emu2413.txt`) and ares (ISC), `snd/opm`, `snd/opl4`, `snd/opna` and `snd/opnb` (by way of Geolith, BSD-3-Clause, `LICENSES/BSD-3-Clause-Geolith.txt`), ported from
ymfm (BSD-3-Clause, `LICENSES/BSD-3-Clause-ymfm.txt`), `snd/mt32`, ported from Munt (LGPL-2.1-or-later, `LICENSES/LGPL-2.1-Munt.txt`), and `cpu/h8`, `cpu/m37702`, `cpu/mn10200`, `cpu/adsp21xx`, `cpu/v60`, `snd/multipcm`, `cpu/nec`, `cpu/m68020`, `cpu/upd7810`, `snd/c352`, `snd/tms57002`, `snd/ymf271`, `snd/ymz280b`, `snd/k054539`, `snd/zsg2`, `snd/msm6295`, `snd/qsound`, `io/ata` and `io/z80`, ported from MAME, under
their BSD-3-Clause license too (`LICENSES/BSD-3-Clause-MAME.txt`), except
`libretro/vulkan/libretro_vulkan.h` (MIT, its own header), `app/stb_truetype.h`
(public domain or MIT), `app/gfx/sgsr.frag` (BSD-3-Clause, from Qualcomm's Snapdragon Game Super Resolution:
`LICENSES/BSD-3-Clause-SGSR.txt`), the fonts in `app/fonts/` (SIL Open Font License 1.1,
`LICENSES/OFL-1.1.txt`) and `deps/`: glslang under the licenses in `deps/glslang`, the Vulkan headers in
`deps/vulkan` and SPIRV-Cross in `deps/SPIRV-Cross` Apache-2.0 OR MIT (SPIRV-Cross's Khronos headers under
their own, in `deps/SPIRV-Cross/LICENSES`), libchdr BSD-3-Clause (`deps/libchdr/LICENSE.txt`, its zstd BSD and
its LZMA and miniz public domain and MIT), LZ4 BSD-2-Clause (`deps/lz4/LICENSE`), zlib under the zlib license
(`deps/zlib/LICENSE`), and the rest MIT and public domain, as each file states.
