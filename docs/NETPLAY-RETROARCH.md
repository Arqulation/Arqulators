# Netplay with RetroArch

The app's netplay (`app/net.c`) speaks its own protocol between copies of the app, and RetroArch's
protocol with a RetroArch running the same core. A RetroArch player can join a host on the app, and the
app can join a RetroArch host. This note gives the design: how RetroArch's protocol maps onto the app's
session, and what each side can and can't share. The protocol was read from RetroArch's netplay source
and its `network/netplay/README` for behaviour only; none of its code is used.

## Choosing it

- **Hosting** needs no choice. A host tells a RetroArch player from one of the app's by the first four
  bytes it sends: RetroArch's header opens with `RANP` (or `POKE` for a probe), and an app's hello opens
  with its little-endian length, which can't be those bytes. Besides its own port (55437 by default)
  the host also listens on RetroArch's port, 55435, when that's free, so RetroArch's default port works.
  It answers RetroArch's probe on UDP 55435 too, so RetroArch's lobby on the local network lists it.
- **Joining** is a choice in Netplay: **Join a RetroArch Host...** (port 55435 unless the address gives
  one), or a RetroArch host found by **Scan for Local Hosts**, which sends RetroArch's probe as well as
  the app's and marks the hosts that answer it "RetroArch". From the command line,
  `--connect-retroarch ADDRESS`.
- **RetroArch Password** in Netplay is asked of RetroArch players joining this host, and given to a
  RetroArch host that asks for one. It is RetroArch's own scheme (below); the app's own players never
  need it.

A session has RetroArch players or the app's players, not both: a RetroArch player trying to join a
session with the app's players is told it's full, and an app player trying to join a session with
RetroArch players is refused with the reason. RetroArch carries only what its devices carry (below),
while the app's players share sticks and touch for every port, so the two kinds of player would see
different games.

## The connection

Every message after the opening is a 32-bit command and a 32-bit size, big-endian, then what the command
carries (`NETPACKET`'s size leaves out the 4-byte client number that leads its data).

The connection opens with six 32-bit words each way: the tag `RANP`, the platform (byte order and type
sizes, only shown by RetroArch), compression (zlib for states), the password salt (a host) or the highest
protocol it speaks (a client), the protocol, and a version hash that only makes RetroArch warn when it
differs. The client sends first.

**Protocol.** The app speaks protocols 5 to 8. A client gives 8 as its highest and 5 as its own, the way
RetroArch does, and the host picks the lower of the client's highest and its own. What changes:

- 6 adds chat, pings, and the host's settings (pausing, input latency). The app relays chat to the
  screen, answers pings and pings a host every three seconds for the round trip.
- 7 puts states in a container (`NETPLAY1`, blocks of a four-letter name, a little-endian size and data
  padded to eight bytes; the core's state is the `MEM ` block). The app takes a container and uses its
  `MEM ` block; it sends the core's state on its own, which RetroArch still loads, so it never needs the
  rest of the container (RetroArch's achievement state).
- 8 lets a host carry a joypad port as analog (the device with bit 30 set), so its sticks travel with
  its buttons, and lets a host in lockstep send a state for a frame whose buttons the client already has.
  Joining, the app takes both: the core is given the joypad back, and the state is loaded at its frame
  and the frames after it are run again. Hosting, the app never uses either.

Some RetroArch builds have a host demand protocol 8 when its Analog Joypads or Lockstep setting is on;
the app speaks it, so it can join those too.

## Handshake

| Step | Client | Host |
| --- | --- | --- |
| 1 | header | |
| 2 | | header (salt when it has a password) |
| 3 | `NICK` (32 bytes); `PASSWORD` if salted | |
| 4 | | `NICK` (made unique: "name (2)") |
| 5 | | `INFO` |
| 6 | `INFO` | |
| 7 | | `SYNC`, then `SETTING_ALLOW_PAUSING` and `SETTING_INPUT_LATENCY_FRAMES` (6 and up) |
| 8 | `PLAY` | `MODE` (or `MODE_REFUSED`) |

**Password.** `PASSWORD` carries 64 lowercase hex digits: SHA-256 of the salt as eight uppercase hex
digits followed by the password. The app has its own SHA-256 (FIPS 180-4) for it. A wrong password
gets the connection closed.

**INFO** is the game's CRC, the core's name and the core's version, 32 bytes each. The name must match
(case aside), as RetroArch requires. RetroArch only warns when the version or CRC differ; the app is
stricter, as a different version or game desyncs at once:

- The version must be the core's own version in Together and Off. With Link Mode Separate, RetroArch
  gives the link cable's version instead (the core's netpacket `protocol_version`), so a joining device
  whose host gives another version switches its Link Mode to Separate and checks that.
- The CRC is the CRC-32 of the whole game file (or the archive member), the same on both sides. Hosting,
  a RetroArch player with another game is turned away. Joining, the app looks for the host's game: by the
  name the host's discovery answer gave (RetroArch names a game by its file name without the extension)
  in the game's folder, the game list's folder, each system's folder and the Games folder, and only
  takes a file whose CRC is the host's; otherwise it asks the player to choose their copy, as for the
  app's own host.
- For a core that reads its game's file itself, the app takes the file's CRC, as RetroArch does, but gives 0,
  unknown, for a disc's image, an archive and a file over 64 MiB, which RetroArch reads through. Such a core
  may write to its file (a disk), and a `.cue` and a `.chd` can be the same disc, so there a CRC that differs
  doesn't settle it: the same name without the extension is the same game, and so is the copy the player chose.

**SYNC** is the frame the session is at, the client's number, each port's device, each port's share mode
and clients (a bitmap by client number), the client's name, and the game's save. The host is client 0;
a RetroArch player hosted by the app is numbered by its port (player 2 is client 1). Joining, the app
gives its core each port's device as the host has it (put back when the session ends), takes the save
when its size matches, and from then on counts frames from the sync's frame: frame 0 in the app is the
host's sync frame.

## Together: frames and buttons

The app's Together (and Off, one console shared) already is RetroArch's model: every device runs every
console, each player's buttons for each frame go to every device, a device that guessed wrong goes back
to a kept state and runs the frames again, and the host checks a CRC of its state now and then.

**Hosting.** RetroArch's frame numbers are the session's own. A RetroArch player's buttons for a frame
are only sent to it once every player's buttons for that frame are known (`INPUT`, one per client per
frame, in order). Before a frame's buttons go out:

- a player joining or leaving at that frame is told (`MODE`): a joiner plays from the frame the next
  buttons are for, and RetroArch requires exactly that frame;
- a state asked for (`REQUEST_SAVESTATE`, which RetroArch also sends once just after joining) is sent at
  that frame, from the states kept for going back, so it is the confirmed state;
- the CRC of each check goes out as the check is made (`CRC`, every 180 frames), and RetroArch checks it
  once it has the frame.

A RetroArch player whose buttons run more than three frames ahead of the host is asked to wait
(`STALL`), as RetroArch's host asks, at most every two seconds. Pausing isn't offered
(`SETTING_ALLOW_PAUSING` 0) and the input latency is the host's Input Delay. An out-of-order or
malformed `INPUT` ends that player's connection, as on RetroArch.

**Joining.** Each client's `INPUT` is kept by port, and once every client on a port has sent a frame,
their buttons are merged as the host's share mode says (OR, XOR or vote for buttons; the largest or the
average for sticks) and go into the session as that port's buttons. The host's `INPUT` (or `NOINPUT`
when it watches) also gives the host's frame, which keeps this device in step with it. This device sends
its own players' buttons as one `INPUT` a frame with every port the host gave it. A `MODE` for another
client joins or leaves its ports at the frame given. The host's `LOAD_SAVESTATE` is loaded at its frame;
a `CRC` that differs from this device's state at that frame (once every button before it is known) asks
for the host's state once, until it comes. `STALL`, `PAUSE` and `RESUME` hold this device's frames.

**Devices.** RetroArch's `INPUT` carries each port as its device class has it: a joypad 1 word (the
RetroPad buttons, which are the app's), analog 3 words (buttons, then each stick's x and y), mouse and
light gun 2, keyboard 5. The app's sticks go only with an analog port (or a protocol 8 analog joypad),
the keys only with a keyboard port, the mouse only with a mouse port, and touch and light guns never go; in a session with RetroArch the app's own pads carry exactly that much, so every
device runs the same frames. A port the core gives no device list is a joypad.

**Core options.** RetroArch's protocol carries no core options, while the app's own host sends its
players its options. The two sides must already have the same values of every option that changes what
the core does. In particular, hosting with Link Mode Off sets Shared Controls to Everyone when it was
Off, so a RetroArch player needs Shared Controls on Everyone too.

## Separate: the link cable

With Link Mode Separate each device runs its own console, linked by the core's netpacket interface.
RetroArch does the same when the core registers that interface as netplay starts (arqGBA does with Link
Mode Separate). The core's version in `INFO` is then its link cable's version, which is how each side
knows the other is on Separate.

- Hosting: no frames and no state; the `SYNC` goes out at once with no save, and a `PLAY` makes the
  player linked (`MODE` with no ports) once the core accepts it (`connected`).
- `NETPACKET` carries a client number and the data: to the host, the number is who it's for (0 the
  host, 65535 everyone), and the host passes on what isn't its own; from the host, the number is who
  sent it. The app's own players are numbered the same way, so the core sees the same numbers.

What Separate can share is only what goes over the link cable: each side keeps its own game, save,
options and controls, and nothing is checked between them beyond the core's link version.

## What isn't shared

- Spectating: the app has no watchers. A RetroArch player that asks to spectate leaves, and a RetroArch
  host that only lets this device watch is left with a message.
- A RetroArch player's name is shown, and chat is shown and passed on, but the app has no way to type
  chat.
- Send My Save (the app's own) isn't offered with a RetroArch host; RetroArch's `SYNC` save is used
  instead.
- RetroArch's lockstep: the app's host never runs in lockstep, and joins a lockstep RetroArch host by
  taking its states as it sends them.
- RetroArch's MITM relay and its public lobby aren't used; the local network's discovery is.
