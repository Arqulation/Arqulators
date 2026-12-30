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
| `libretro/linksession.h`, `linksession.c` | Separate's netplay session, arqGBA's: the host keeps the cable (itself and the first player with the same console), hello and roster repeated every half second, a player leaving told to the others, saves passed between the two, and packets of the core's own handed on. `arqCableSeparate` runs on it; arqGBA runs its own transfers on it. |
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
  together comes in as far apart as it was sent, so a burst isn't lost to overruns. A console whose
  port sends whenever it likes (the Gamate's) gives the longest gap that's kept,
  `arqCableSeparateLongestGap`, or one thing late on the network makes all after it late.
- **Exact**, arqGBA's: whoever last put something on the cable leads, and says how far it has got every
  16 lookaheads; the other follows just behind, taking what it sends at the very tick it arrives. When
  the follower sends, the lead passes to it, and the old leader moves its link clock back to meet what
  arrives. Both sending at once, the host keeps the lead. A follower waits at most 60 ms in a frame for
  the leader, then runs on and lines up again when it next hears it. The network's delay slows both
  consoles, so it wants a short ping (arqPCKT's measures: links to about 4 ms each way, not 8).
- **Exact at even intervals**, for a core that gives `arqCableSeparateInterval` (the Gamate's): neither
  leads. Both run one interval and swap what they sent in it. If either sent something the other hadn't
  run with, both go back to the interval's start and run it again, each byte arriving at its own tick;
  when a swap changes nothing, both go on. The games can't tell it from a cable, and the network only
  slows them: one swap for an interval nothing was sent in, two or three for one with bytes. The core
  keeps a copy of the console at each interval's start and gives the cable's `again` its end. (Having
  what's sent arrive an interval later instead takes one swap always, but a Gamate game then fails to
  start its match about one time in four; with an eighth of a frame it's still one in thirteen.) A console that hears nothing for
  2 seconds runs on alone, and the host starts the count again when the other is back.

The protocol string given to `arqCableSeparate` has the timing added, so our app joins a
RetroArch host only with the same. RetroArch itself joins players who differ, with a warning; the link then
says so when it hears a packet of another kind, or, with Exact at even intervals, nothing for 3 seconds.
RetroArch also drops what's sent while it lets a player in, so that start is repeated until it's answered. The host and the first player to join share the cable.

## The session

`libretro/linksession.h` is the netplay session under Separate, for a core whose cable isn't the event
cable above (arqGBA's transfers) as much as for `arqCableSeparate`. A core gives it a protocol string,
how many players the host takes, and hooks: the session starting and stopping, the cable changing, its
own packets, a player leaving, every frame and every half second, and a save arriving. The console a
player runs (`arqLinkSessionSetKind`) decides who shares the cable. Its packet types are 1 (hello),
2 (roster), 9 (gone) and 10 (save), where arqGBA has always had them, so arqGBA's packets are as they
were; a core's own are any others (the event cable's are 3 and 4).

## Later, perhaps: arqGBA's transfers on the event cable

arqGBA shares the session, but its transfers stay its own (2026-12-17): a transfer is a request and a
reply (start and end cycles, the other console's answer as of the start, or the end in multiplayer, the
clocking console waiting for it), and Exact's follower stops with one event scheduled in the GBA's own
timing. The event cable instead has the console look at it every so often, which would add work on the
GBA's hot path while linked; and arqGBA's Together runs two to four consoles in one copy, faster than two
copies on two threads.

To put it on the cable one day: a transfer becomes events (the request with its start, end and 32-bit
data, the answer), with room for wider values in `ArqCableEvent` (its padding fits a `uint32_t` without
changing its size), and the cable answers a new question, how far the console may run before it must
look (`horizon(tick)`: the other's progress plus the lookahead in Together, the grant plus the lookahead
for an Exact follower, no limit otherwise), so the GBA keeps one scheduled stop instead of looking.

It was left for later because it would change how arqGBA's transfers are timed, which its players rely
on, for little gain: every packet would change, the wireless adapter's messages (up to 100 bytes) don't
fit an event, and two devices in RetroArch netplay would need checking again by hand, since nothing here
runs RetroArch on two devices yet.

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
5. Separate is `arqCableSeparate(environment, on, exact, lookahead, "arqXXX link 1", "Link cable")`. A core
   whose transfers aren't events (arqGBA's) uses the session in `linksession.h` directly instead.
6. States: the second console's and the cable's follow the first's (`arqPairStateSize`, `arqPairSave`,
   `arqPairLoad`); `arqPairReset` resets both.
7. CMake: an object library of the core's sources and its libretro frontend, then
   `arqulators_pair_object(<objects> PAIR_OBJECT)`, and `${PAIR_OBJECT}` in the libretro core's and the
   app's sources. Code that only the first copy has (starting the second) goes under `#if !defined(ARQ_PAIR_COPY)`.

A console that already runs two machines in one copy (arqGBA's, arqGEN's Game Gears, arqMOS's Gamates)
can keep that for Together and take only Separate from here; the cable is the same either way.
