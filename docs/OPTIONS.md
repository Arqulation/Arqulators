# Core options: one layout for every emulator

Each core gives its options once, as libretro definitions with categories. RetroArch shows them, and so
does the app, so this one list is the layout in both. Every emulator follows the same sections, in the
same order, so that a setting is where a player expects it whichever emulator they are in.

## Sections

Every option is in one of these sections. A core leaves out the sections it has nothing for, and keeps
this order for the rest: in its categories, and in its definitions.

| Order | Key | Name | What goes in it |
| --- | --- | --- | --- |
| 1 | `system` | System | The machine: which mode or model, region, BIOS or boot ROM, the intro, CPU emulation and its clock, the real-time clock |
| 2 | `video` | Video | The renderer and resolution first, then the picture: shape, cropping, colour, filters, screen effects |
| 3 | `audio` | Audio | Output, quality and filters, then each chip's or channel's volume and position |
| 4 | `input` | Input | What is plugged into each port, then how the pad behaves (turbo, sticks, deadzones, rumble), sensors, light guns and mice, button combos |
| 5 | `link` | Link | Two or more consoles played together: the link mode, the players, the connection, the screens |
| 6 | `media` | Media and Saves | What is read and written: discs and the drive, cartridges in the slot (lock-on, multicarts, cheat cartridges), memory cards and paks, save files and backups |
| 7 | `advanced` | Advanced | What a player rarely needs: layer and channel toggles, compatibility switches, logging |

Two rules decide the cases the table leaves open:

- **Anything that keeps a game's data is in Media and Saves**, wherever it plugs in. A memory card, a
  controller pak, a backup cartridge and the save folder all are. A rumble pak is not: it is Input.
- **Speed is in System: Performance**: threads, frame skip, low-memory modes and anything else that
  trades accuracy or memory for speed. CPU emulation itself (an accuracy mode, interpreter or
  recompiler, the clock) stays at the top of System.

## Groups

A section with a distinct part of its own gives it a group: category key `<section>_<name>`, name
`<Section name>: <Group name>` (`video_lcd`, Video: LCD Effects). The app shows a group under a heading
on its section's page; RetroArch shows it as its own entry after its section. Keep groups few, since
every one is another entry in RetroArch's list. The usual ones:

| Key | Name |
| --- | --- |
| `system_clock` | System: Clock |
| `system_performance` | System: Performance |
| `video_lcd` | Video: LCD Effects |
| `audio_channels` | Audio: Channels |
| `input_guns` | Input: Light Guns and Mice |
| `input_sensors` | Input: Sensors |
| `link_players`, `link_connection`, `link_screens` | Link: Players, Connection, Screens |
| `media_discs` | Media and Saves: Discs |
| `media_cartridges` | Media and Saves: Cartridges |
| `media_cards` | Media and Saves: Memory Cards (or Paks) |

A group's categories entry comes right after its section's (after the section's earlier groups), and
its options come after the section's own.

## Order within a section

- What most players change comes first: in System the mode or model, region and BIOS; in Video the
  renderer and resolution; in Input the devices in each port.
- An option that only matters when another is set comes straight after that one (a master switch, then
  what it unlocks), and is hidden while it doesn't apply.
- Experimental options come last in their section, and say so in their help.

## Text

- **Labels** in title case, short, without the section's name in them ("Ghosting" in Video: LCD
  Effects). `desc` is what a frontend without categories shows, so it keeps what is needed to make
  sense on its own ("LCD Ghosting"); `desc_categorized` drops it.
- **Help** is one or two plain sentences: what it does, what it costs, and "Applies on Restart." when it
  does.
- **Values** keep their strings; their labels read Off and On for `disabled` and `enabled`.
- **One Frame Late** is the name, in every emulator, for showing each picture a frame after it was made so
  that it is drawn while the next frame runs: an option of its own, or a value of the threaded video's.
  Its help starts "Faster when drawing is what slows the game down, for one frame more input lag".
- **Left Stick as D-Pad** is the name, in every emulator, for the left stick pressing the D-pad: key
  `arq_<system>_left_stick_dpad`, in Input, on by default, made with `libretro/stickdpad.h`. Its help is "The
  left stick presses the D-pad too. Off: the game ignores the left stick." The stick keeps its own job, whatever
  the option says, on a port whose device or game uses it: a paddle, wheel, spinner, pen, light gun, mouse or
  analog pad. The input descriptors name the stick by what it does on that port, and leave it out when it does
  nothing.
- Public text names no games (see STRUCTURE.md).

## Keys never change

Players' saved settings, per-game overrides and frontends such as RetroForge refer to options by key, so
a key and its value strings stay as they are when an option moves or is relabelled. A key that must
change is copied by Arqulators' migrate (`libretro/migrate.h`), as the rename from arm to arq was.

## Checking a core

`tools/optcheck.c` loads a core and checks its options against this file:

```sh
optcheck core.so                     # the sections, the order and the text rules
optcheck core.so --dump > before.tsv # every category and option, one per line
optcheck core.so --same-as before.tsv
```

`--same-as` fails unless every key, value and default is the same as in the earlier dump, so a change
that only moves and relabels options can be shown to be that.
