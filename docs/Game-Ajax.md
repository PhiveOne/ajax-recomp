# Ajax

![Ajax, running in ajax-recomp](images/ajax.jpg)

| | |
|---|---|
| Board | Konami GX770 (1987, Konami) |
| Set | `ajax` |
| Status | **Playable** on Windows. In scripted runs the translated program and the interpreters are identical: processors, memory, picture and sound |
| Romset | `ajax.zip` |
| Tested SHA-256 | `531dfb59b1598934b9f5e2247661af3e0f0696b30b973bb74897cb97e75a43c4` (the zip tested; yours may differ, as the ROMs in it are checked one by one) |
| Resolutions | 224×312, upright |

## Controls

| | Player 1 | Player 2 | Controller |
|---|---|---|---|
| Move | Arrow keys | Keypad 8, 2, 4, 6 | D-pad, left stick |
| Shot, missile, super weapon | S, D, F | Keypad 7, 9, 1 | A, B, X |
| Start / Coin | Enter / 5 | Keypad Enter / 6 | Start / Back |

## What it needed

- **Three processors.** The Konami 052001 and the HD6309E are described in one table,
  which writes both the translated code and the interpreters it is checked against.
- **Jump tables.** Following the program from its start finds only about 30 % of the
  code. What a run reaches beyond that is added in the next build.
- **The 3D stages.** A save state from stage 2 was used to find and check code that
  a run from power-on never reaches.
- **Sprites and layers** follow the order of the board's chips, with their shadows
  and zoom. A frame of the demo is the same as MAME's, pixel by pixel.

## Extras

Features not normally available in the arcade game, added by the port.

The board's DIP switches are in the port's menu, under **Game options**: press Esc to
open it. Most are read at power-on, so use **Reset game** after a change.

| Extra | What it does |
|---|---|
| **Coin A** | 4 coins for 1 credit to 1 coin for 7 credits, Free Play. 1 coin for 1 credit is the factory's |
| **Coin B** | The same, with No Coin B instead of Free Play |
| **Lives** | 2, 3, 5, 7. 3 is the factory's |
| **Cabinet** | Upright, Cocktail |
| **Bonus Life** | 30000 150000, 50000 200000, 30000, 50000. The first is the factory's |
| **Difficulty** | Easy, Normal, Difficult, Very Difficult. Normal is the factory's |
| **Demo Sounds** | Off, On. On is the factory's |
| **Flip Screen** | Off, On |
| **Upright Controls** | Single, Dual |
| **Service Mode** | Off, On |
| **Control in 3D Stages** | Normal, Inverted |

**In every port**, on the other pages of the Esc menu:
- **States:** save states, nine slots with a picture of each (F7), and rewind (F8;
  off by default).
- **Cheats:** cheats for the main processor's RAM.
- **Controls:** rebindable keys and controllers, and rapid fire at 1 to 30 presses
  a second.
- **Graphics:** display shaders: sharp, CRT, smooth, LCD and monochrome.
- **Display:** the picture can be turned, for a monitor on its side.
- Fast forward: hold Tab.

## Known issues

- Play tested; which stages is not recorded.
- The stages after stage 2 are not checked. Code not seen before runs on the
  interpreter.
- Play and the 3D stages are not compared with MAME, only the demo.
- Flip Screen is not tested.
