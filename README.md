# ESP32 Arcade

A tiny handheld-style arcade for the ESP32: a 128×64 OLED, four buttons, and two games, a platformer and Snake, with a menu to pick between them.

<img src="photo/IMG_3923.jpeg" alt="The platformer running on a breadboard build with an OLED display and four buttons" width="400">

## Games

**Platformer.** Three side-scrolling levels: Green hills, Sky bridges and Spike fortress. Collect coins, stomp slimes, avoid spikes and pits, and reach the door. You have three lives, and your best completion time is saved.

**Snake.** The classic. The snake speeds up as it eats, and hitting a wall or yourself ends the game. Your best score is saved.

Records are stored in the ESP32's flash, so they survive a power cycle.

## Controls

| Button | Menu | Platformer | Snake |
| --- | --- | --- | --- |
| UP | Previous item | Jump (hold to jump higher) | Turn up |
| DOWN | Next item | Hold to run | Turn down |
| LEFT | – | Move left | Turn left |
| RIGHT | Start game | Move right | Turn right |

- **Quit to the menu:** hold LEFT + RIGHT for one second during a game.
- **After a game ends:** UP or RIGHT plays again, DOWN or LEFT returns to the menu.

## Hardware

- ESP32 development board (`esp32dev`)
- SSD1306 128×64 I2C OLED at address `0x3C`
- 4 push buttons
- Breadboard and jumper wires

The top 16 pixel rows hold the score and titles in most screens, which suits a two-color yellow/blue OLED. A single-color one works too.

### Wiring

| Component | ESP32 pin |
| --- | --- |
| OLED VCC | 3V3 |
| OLED GND | GND |
| OLED SDA | GPIO 21 |
| OLED SCL | GPIO 22 |
| UP button | GPIO 32 |
| DOWN button | GPIO 33 |
| LEFT button | GPIO 25 |
| RIGHT button | GPIO 26 |

Connect the other side of each button to GND. The internal pull-ups are enabled, so no external resistors are needed.

## Getting started

You need [PlatformIO](https://platformio.org/), either the VS Code extension or the command-line tool. It downloads the required libraries on the first build.

```bash
git clone https://github.com/RossKvit/esp32-games.git
cd esp32-games
pio run --target upload
```

If the screen stays blank, open the serial monitor with `pio device monitor`. The message `OLED не знайдено!` ("OLED not found!") means the display did not initialize; check its wiring and I2C address.

### Run in the simulator

You can play without any hardware using [Wokwi for VS Code](https://docs.wokwi.com/vscode/getting-started):

1. Build the firmware with `pio run`.
2. Open `diagram.json` in VS Code and start the simulation.
3. Play with the arrow keys.

## Adding or editing levels

Platformer levels are plain text maps in the `LEVELS` array in [`src/main.cpp`](src/main.cpp):

| Symbol | Meaning |
| --- | --- |
| `.` | Empty space |
| `#` | Ground |
| `B` | Brick |
| `o` | Coin |
| `^` | Spikes |
| `e` | Slime spawn point |
| `D` | Exit door (two tiles tall) |

Each level has 8 rows of equal length, at most 128 characters wide, with up to 16 slimes. The player always starts near the left edge, so leave solid ground there. When adding a level, also update `NUM_LEVELS` and `LEVEL_NAMES`.
