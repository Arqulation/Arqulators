# Link Mode: two consoles on one cable

A handheld's link cable (or infrared) joins two consoles. The emulators offer it the way arqGBA's Link
Mode does:

- **Together**: both consoles on every device. The second is another copy of the core, running its frame
  on a thread of its own at the same time as the first. The cable between them is exact and the same
  every time, so run-ahead, states and RetroArch's netplay (both consoles on each device, each player's
  controller on their own) all work.
- **Separate**: one console on each device, joined through RetroArch's netplay packets, with Standard or
  Exact timing (Separate Timing).

Arqulators has the parts every core shares. Each console's port (its registers, bit times, interrupts)
stays in its emulator.

| File | What it is |
| --- | --- |
| `common/cable.h` | The console's side: `struct ArqCable` (send, receive, progress, lookahead) and `struct ArqCableEvent`. A console that takes a `const struct ArqCable*` works in both modes. |
| `libretro/linkmode.h`, `linkmode.c` | The two cables: `arqCableTogether` (two copies, lock-step) and `arqCableSeparate` (netplay packets, Standard and Exact). |
| `libretro/pair.h`, `pair.c` | The second console: starting the second copy, its thread, its picture, sound and controls, its options and save folder, and its part of a state. |
| `cmake/pair.cmake`, `arqulators_pair_object` | Building the second copy into the library: one object whose names are its own but its libretro functions, renamed `arqpair_retro_*`. The libretro core and the app both get it, on every system. |

## The cable, as a console sees it

Times are the console's link ticks since it started, counted alike by both consoles (a bit's time, CPU
states, clocks: the console chooses). Something put on the cable names the tick it reaches the other
(when its last bit is in), at least the lookahead after it was sent.

- `send(tick, event)`: something this console put on the cable at its tick.
- `receive(tick, listening, &event)`: the next thing that has arrived by the tick. Listening (the port
  on), it waits until the other console has got far enough that nothing more can arrive by then; not
  listening, it gives only what's already come, which the console drops.
- `progress(tick)`: how far this console has got, given now and then.
- `lookahead()`: the least ticks between sending and arriving.

Event kinds: `ARQ_CABLE_BYTE` (a byte, with its bit-rate setting in `extra`), `ARQ_CABLE_LINE` (a line's
level, or several lines as bits), and the console's own from `ARQ_CABLE_OWN`.

**A console must look at the cable more often than the lookahead.** In Together each console waits for
the other to get within the lookahead of where it is; a console that looks less often than that waits
on one that waits on it, and both stop. (arqPCKT's Pokémon mini looks every 128 states for an infrared
lookahead of 256.)

## Separate's timings

- **Standard**: each console runs at its own pace and takes what came when it next looks. What comes
  together comes in as far apart as it was sent, so a burst isn't lost to overruns.
- **Exact**, arqGBA's: whoever last put something on the cable leads, and says how far it has got every
  16 lookaheads; the other follows just behind, taking what it sends at the very tick it arrives. When
  the follower sends, the lead passes to it, and the old leader moves its link clock back to meet what
  arrives. Both sending at once, the host keeps the lead. A follower waits at most 60 ms in a frame for
  the leader, then runs on and lines up again when it next hears it. The network's delay slows both
  consoles, so it wants a short ping (arqPCKT's measures: links to about 4 ms each way, not 8).

The protocol string given to `arqCableSeparate` has the timing added, so RetroArch joins only players
who chose the same. The host and the first player to join share the cable.

## Taking it up in a core

1. The console takes a `const struct ArqCable*` (NULL when nothing is plugged in) and calls it from its
   port, at a tick count it keeps while linked. Nothing else changes when it is NULL, so unlinked play
   runs as before.
2. The libretro frontend exports `retro_<core>_together(struct ArqCableShared*, unsigned side)`, which
   gives the console `arqCableTogether(shared, side)`. Because its name starts `retro_`, the second copy
   keeps it, as `arqpair_retro_<core>_together`.
3. Each frame of `retro_run` is between `arqCableFrameBegin()` and `arqCableFrameEnd()`. With Together on,
   `arqPairFrameStart(player 2's buttons)` before the first console's frame and `arqPairFrameEnd()` after
   it, then the core shows both pictures (`arqPairPicture`) and mixes or chooses the sound (`arqPairSound`).
4. Together starts with `arqPairStart(&arqPairCore, &setup, game, ...)`, where `ARQ_PAIR_CORE(<core>_together)`
   defines `arqPairCore`, then `arqCableTogether(arqPairCable(), 0)` for the first console. The setup
   names the second console's save folder, the cable's lookahead, how much sound to keep, and the options
   it sees differently (its Link Mode off, and anything it can't share with the first).
5. Separate is `arqCableSeparate(environment, on, exact, lookahead, "arqXXX link 1", "Link cable")`.
6. States: the second console's and the cable's follow the first's (`arqPairStateSize`, `arqPairSave`,
   `arqPairLoad`); `arqPairReset` resets both.
7. CMake: an object library of the core's sources and its libretro frontend, then
   `arqulators_pair_object(<objects> PAIR_OBJECT)`, and `${PAIR_OBJECT}` in the libretro core's and the
   app's sources. Code that only the first copy has (starting the second) goes under `#if !defined(ARQ_PAIR_COPY)`.

A console that already runs two machines in one copy (arqGBA's, arqGEN's Game Gears, arqMOS's Gamates)
can keep that for Together and take only Separate from here; the cable is the same either way.
