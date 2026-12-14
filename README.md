This repository is no longer actively maintained.

# Conway's Game of Life — LilyGo T-Display-S3

A self-evolving Conway's Game of Life running on the LilyGo T-Display-S3, featuring a Genetic Algorithm that learns over time, and a two-team battle mode where colonies fight for territory.

---

## Features

- **Solo Evolution mode** — a single colony seeds from the centre of the screen and evolves over time to spread further and survive longer
- **Battle mode** — two teams (A and B) start at opposite ends of the display and fight for territory using majority-colour birth rules
- **Genetic Algorithm** — each mode runs an independent GA that evolves starting seed parameters (size, density, shape, noise) across generations
- **Toroidal wrapping** — cells wrap at screen edges, allowing patterns to travel indefinitely
- **Live HUD** — shows generation count, best ever score, current seed, and a live elapsed timer
- **Colour cycling** — cycle through 9 solo colours or 6 battle colour pairs with a button press
- **Pause** — hold both buttons for 1 second to pause, press any button to resume
- **Splash screen** — end-of-round stats with a 60-second auto-advance countdown
- **Secret easter egg** — leave it running for 49 days, 17 hours, 2 minutes and 47 seconds to unlock a special congratulations screen

---

## Hardware Required

- **LilyGo T-Display-S3** (standard, non-touch version)
- USB-C data cable (not a charge-only cable)
- A computer with Arduino IDE 2 installed

---

## Software Setup

### Step 1 — Install the ESP32 board package

1. Open Arduino IDE 2
2. Go to **File → Preferences**
3. Add the following URL to *Additional boards manager URLs*:
```
https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
```
4. Go to **Tools → Board → Boards Manager**
5. Search for `esp32` and install the package by Espressif Systems

### Step 2 — Install TFT_eSPI

1. Go to **Sketch → Include Library → Manage Libraries**
2. Search for `TFT_eSPI` by Bodmer and install it

### Step 3 — Configure TFT_eSPI for the T-Display-S3

This is the most important step. TFT_eSPI needs to know which display it is talking to.

1. Find your TFT_eSPI library folder:
   - **Windows:** `Documents\Arduino\libraries\TFT_eSPI\`
   - **Mac/Linux:** `~/Arduino/libraries/TFT_eSPI/`
2. Open `User_Setup_Select.h` in a text editor
3. Make sure **only** this line is uncommented (all others should have `//` in front):
```cpp
#include <User_Setups/Setup206_LilyGo_T_Display_S3.h>
```
4. Comment out the default line if it is active:
```cpp
//#include <User_Setup.h>   // ← make sure this has // in front
```
5. Save the file

### Step 4 — Select the correct board

1. In Arduino IDE go to **Tools → Board → ESP32 Arduino**
2. Select **LilyGo T-Display-S3**
3. Connect your board via USB-C
4. Go to **Tools → Port** and select the port your board appears on

### Step 5 — Upload the sketch

1. Open `GameOfLife_TDisplayS3.ino` in Arduino IDE
2. Click the **Upload** button (→ arrow)
3. If the upload fails with a connection error, hold the **BOOT button** on the board while the IDE says *Connecting…*

> **Note:** If your board doesn't appear on any port, you may need to install the CH9102 or CP210x USB driver for your operating system.

---

## Controls

| Action | Button |
|---|---|
| Cycle cell colour | Left button (GPIO 0 / BOOT) |
| Skip current round | Right button (GPIO 14) |
| Pause / unpause | Hold both buttons for 1 second |
| Select mode / confirm | Left = toggle, Right = confirm (on mode select screen) |
| Continue after splash | Press any button |

---

## How the Genetic Algorithm Works

Each run uses a **chromosome** — a set of 4 genes that describe how the starting grid is seeded:

| Gene | Description |
|---|---|
| `seedRadius` | How large the starting cluster is (fraction of grid) |
| `density` | How many cells start alive within the cluster |
| `noiseFrac` | How many scattered cells appear outside the cluster |
| `shape` | Blend between a circular and square seed shape |

After each pool of 8 chromosomes has run, the top 4 are kept and bred via **crossover and mutation** to replace the bottom 4. Over many epochs the GA converges on seeds that spread further and survive longer.

**Fitness** is scored as:
```
fitness = generations survived + (spread % × 200)
```

In **Battle mode**, each team has its own independent GA pool. The winner of each round scores the full generation count; the loser scores half. This drives both teams to evolve increasingly aggressive expanding strategies.

---

## Battle Mode Rules

- Team A seeds in the **top quarter** of the screen, Team B in the **bottom quarter**
- Standard Conway survival rules apply (2 or 3 neighbours keeps a cell alive)
- **Birth rule:** a dead cell with exactly 3 neighbours is born as whichever team has the majority of those neighbours. A tie produces no birth
- The round ends when one team is wiped out, both teams stagnate, or you press skip

---

## Troubleshooting

**Black screen after upload**
- Check that `User_Setup_Select.h` has only `Setup206` uncommented
- Make sure `#include <User_Setup.h>` is commented out
- Close and reopen Arduino IDE after changing TFT_eSPI config files

**Upload fails**
- Hold the BOOT button on the board while the IDE says *Connecting…*
- Try a different USB cable — charge-only cables won't work
- Check the correct port is selected under Tools → Port

**Display works but cells don't appear**
- Verify the board selected is LilyGo T-Display-S3, not a generic ESP32-S3

---

## Customisation

These values can be changed at the top of the sketch:

| Define | Default | Description |
|---|---|---|
| `FRAME_DELAY_MS` | 45 | Milliseconds between generations (lower = faster) |
| `STALE_LIMIT` | 60 | Generations of no change before round ends |
| `GA_POP_SIZE` | 8 | Number of chromosomes per GA pool |
| `GA_MUTATION_RATE` | 0.20 | Probability of gene mutation |

---

## Secret

There is a hidden screen that appears if the board runs continuously for **49 days, 17 hours, 2 minutes and 47 seconds** — the point at which the ESP32's internal millisecond counter overflows. Good luck.

---

## Licence

MIT — feel free to use, modify, and share.
