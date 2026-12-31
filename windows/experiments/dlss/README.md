# DLSS for Saros

Saros contains Sony's upscaler plugin for the PS5 Pro. This library lets the game use it on a PC, and NVIDIA's DLSS does the work in its place.

**Status: experiment.** It runs at the start of the prologue on one PC (Windows 11, RTX 4070 SUPER, 3440x1440). Later parts of the game and other cards have not been tried.

## How it works

1. The game's plugin loads `libScePsml_debug.prx` and asks it for each step. The library of the kit refuses the first call, so the game never uses the plugin. The library in this directory answers instead.
2. The plugin asks once whether the console is a PS5 Pro, and leaves if it is not. The whole game shares that answer. So the console stays a normal PS5, and only the one jump after the question is changed, in memory, when the library is loaded. The library looks for the code around it. If that is not there exactly once, it changes nothing.
3. For each frame the game hands over the picture, its depth, the motion of every pixel and the tiny shift of the camera. The library writes them into the game's command buffer, in the form that the renderer already knows. The renderer passes them to DLSS.

The plugin stays closed until the renderer reports that DLSS really runs. With another graphics card, an old driver, without NVIDIA's file or with a renderer that does not know this library, the game simply keeps its own upscaler.

## What you need

- A GeForce RTX card.
- The renderer with [patches 75 and 76](../renderer-fixes/README.md).
- NVIDIA's file `nvngx_dlss.dll`. It is not part of this repository. The launcher takes the one that you put into a folder `dlss` beside the kit's `windows` folder, or else the newest one that the graphics driver keeps in `C:\ProgramData\NVIDIA\NGX\models`.

## Build and install

With LLVM-MinGW, in this directory:

```powershell
x86_64-w64-mingw32-clang++ -std=c++20 -O2 -Wall -shared -static -o libScePsml_debug.prx psml.cpp psml.def
```

`python install.py KIT libScePsml_debug.prx` puts the file into an extracted kit and writes its checksum into the kit's manifest. `python install.py KIT original` brings the old one back.

Then choose **Upscaling: NVIDIA DLSS** in the PC settings. Quality draws 67 percent of the width and height, Balanced 58, Performance 50, and DLAA draws all of it. The game always draws the same number of pixels then. Its dynamic resolution is off.

Without the launcher's option, these variables do the same: `KYTY_TRINITY=1`, `KYTY_PSSR_UPSCALER=DLSS` and `KYTY_DLSS_FOLDER` with the folder of `nvngx_dlss.dll`. Set `r.ScreenPercentage` and `r.DynamicRes.*` yourself in that case. `KYTY_PSSR_UPSCALER=FSR` with `KYTY_FSR_FOLDER` is prepared in the same way, but has not been tried.

The log shows whether it works:

```text
DLSS: upscaling PSSR with the model in ...
[psml] the game may use its upscaler plugin
[psml] context for 3440x1440
DLSS: mode 1, 1720x720 to 2000x840 up to 3440x1440
```

## Measured

Frames per second with a limit of 60, on an RTX 4070 SUPER at 3440x1440, with the PS5's quality levels, ray tracing on and patches 01 to 77. The first two columns are 48 seconds of running and full turns through the rubble at the very start of a new game, one run each. Fights are not in it. The last column is the heaviest view found so far.

| | Start of the game, average | Slowest second | Hall after the prologue begins, standing |
|---|---|---|---|
| DLSS Balanced, fixed 58 percent | 60.0 | 59 | 57.8 |
| Game's own upscaler, fixed 58 percent | 59.8 | 58 | 55.7 |
| DLSS Quality, fixed 67 percent | 56.9 | 52 | |
| Game's own upscaler, fixed 67 percent | 53.4 | 49 | |
| Game's own upscaler, 50 to 75 percent, chosen by the game | 59.9 | 59 | 54.7 and 56.7 |

DLSS saves time: at 67 percent it is 3.5 frames per second faster than the game's own upscaler at the same resolution. And the picture is better: compared with one at the full resolution, DLSS has cleaner edges, less grain in the haze, and keeps more detail while the camera turns. The signs of the motion and of the camera shift were tried in all combinations, and the ones used here come closest to the full picture.

## Not done yet

- Other cards, other resolutions of the screen, and later parts of the game.
- The launcher's option in a real start. In these runs I gave the game the same settings directly. The option has passed the launcher's tests.
- Pictures of fast fights. Standing, turning and walking look right.
- Frame generation.
- HDR. The game draws a normal picture here.

## Sources

- The parameter layouts, most checks and the packet: `src/libs/libPsml.cpp` of [KytyPS5](https://github.com/yumlevi/KytyPS5) at `c22fa47`, GPL-2.0. The renderer's DLSS code is from the same project.
- That the console can stay a normal PS5: [Archstone](https://github.com/FateController/Archstone), GPL-2.0.
- [AnyPS5](https://github.com/boykopovar/AnyPS5) describes the same functions in `libScePsml_debug`.
- This directory: GPL-2.0.
