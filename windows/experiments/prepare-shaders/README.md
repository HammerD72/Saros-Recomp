# Prepare the shaders before the game starts

A patch for the performance renderer of [PC Kit v0.4.0 RC3](../pc-kit-rc3/README.md). With it, the launcher can build all shaders on the kit's list once, before the game starts, in a process of its own and without a window. The launcher's part is [prepare_shaders.py](../../drop_in/prepare_shaders.py).

**Status: built, measured without the game, and in use in more than 160 runs of the start of the prologue on one PC** (December 27 and 28, together with the [renderer fixes](https://github.com/HammerD72/Saros-Recomp/pull/8)). The changes of the evening of December 28 ([one store for both](#one-store-for-both)) came after these runs. They have been in two runs of the same part of the game so far, one of them with an emptied driver cache.

## Why

RC3 builds the shaders on its list while the game is already starting. That works for a short list. With a longer one the game is in play before the list is done, and then it waits for shaders that are still in the queue. In a test on 27 December with a list of 3,212 shaders, 17 of the 230 graphics pipelines from the kit's own list were still missing 78 seconds after the start. With the kit's list alone (758 shaders) everything was ready after 13 to 15 seconds.

## What it does

- The renderer gets one more function, `KytyPrepareShaders` ([KytyPrepare.h](prepare-shaders.patch)). It opens the graphics card without a window and works through the list with the same code as a start of the game.
- The results go where the next start looks for them: `PPSA07631.shaders` and `PPSA07631.bin` in the installation's `play/_PipelineCache`, and the graphics driver's own cache. The preparation runs under the file name of the game, so that both [share that cache](#one-store-for-both).
- The launcher remembers for which renderer, list, settings and graphics driver it was done, and does it again only when one of them changes, or when somebody has emptied the driver's folder. After a change of the driver it deletes the old files first.
- A failure never keeps the game from starting. After two failures with the same files the launcher leaves the step out, until `--prepare-shaders` asks for it.
- When the player skips it or it fails, the launcher sends `KYTY_LIST_PREPARED=partly`. The renderer then builds the missing shaders while the game runs. Before, such a start built every stored shader first, one after the other, with a black screen.
- When everything is prepared, the launcher tells the renderer so with `KYTY_LIST_PREPARED=1`. The renderer then no longer creates every pipeline of the list at the start and keeps it, but creates each one when the game first uses it. The driver has it in its cache, so that takes a fraction of a millisecond, and the game needs less memory.
- With that setting it also sends `KYTY_ASYNC_COMPUTE=0`. RC3 leaves a compute shader that looks like a particle effect out of the frame until its pipeline exists, and drops its work for good when the game asks for it only once. The shaders that unpack the scenery look like that too. When pipelines are created at their first use, the first upload of the scenery was therefore lost every time: walls were missing, or came and went with the distance. Found on December 28. Before, the big walls beside the first gate were missing in 3 of 3 runs, after loading a saved game and restarting the cycle. With the setting they were there in 2 of 2. Patch 41 of the renderer fixes corrects the rule itself.
- At the start of the game the renderer looks for 16 of the prepared shaders and writes into the log how many the driver has. When more than half are missing, it builds the lists again while the game runs. A single prepared shader that the driver had to build again gets a line in the log.
- The renderer writes `PPSA07631.bin` only when something new is in it. Before, it wrote the whole file every minute while prepared pipelines were being used: 13 times 480 to 490 MB in a session of 14 minutes, 6 of them without anything new.
- A start without this step works as before. `KYTY_PREPARE_THREADS` in `performance-environment.json` sets the number of threads for the preparation. The default is half of the processor's threads.

## One store for both

Until the evening of December 28, the game could not read most of what was prepared on a PC where it had been played before.

Graphics drivers keep apart what different programs have built. NVIDIA's has one file for each program name. After about 1,300 shaders it makes up a dictionary for that file, and packs everything new with it. The preparation ran in `python.exe` and the game is `Saros.exe`, so each had a file and a dictionary of its own. `PPSA07631.bin` takes in shaders packed with either, but keeps only one of the dictionaries. What is packed with the other one cannot be read. The driver then builds the shader again and does not report anything.

In a session of 14 minutes the game waited 26 times for a compute shader for 0.1 seconds or more, 7.9 seconds in all. 20 of these waits, 6.6 seconds, were for shaders that had been prepared.

The launcher now starts the preparation from a copy of the kit's `python.exe` with the name `Saros.exe`, in the same folder. The driver then keeps one file for both. Fetching 170 large compute shaders that were prepared and that the game had never used, with a test program under the name of the game:

| | Together | Median | Longest |
| --- | ---: | ---: | ---: |
| One file for each program | 100.1 s | 367 ms | 3.2 s |
| One file for both | 0.12 s | 0.6 ms | 2.3 ms |

In the game, from the start through a restart of the cycle to the first gate. The driver's file held only what the preparation had put there. One run each:

| | The kit's list | The longer list |
| --- | ---: | ---: |
| Waiting for shaders | 26.9 s | 0.04 s |
| Longest wait | 1.1 s | 0.002 s |
| Draws left out for a moment | 318 | 0 |
| Slowest second of the walk | 47 fps | 59 fps |

This is the best case: the longer list was recorded on this route, among others. A shader that is not on it is still built when the game first needs it.

When the driver's files are gone, but the launcher still counts on them, a start takes 5 seconds longer, and the renderer builds the longer list while the game runs. On the same walk the slowest second was then 53 fps, and nothing was left out.

By what other projects report, AMD's driver also puts the file name of the program into what it stores, so there the same name should matter just as much. This was measured on one NVIDIA card only.

Steam gives every program that it starts a place of its own for the driver's shaders. The launcher does not use that place, so a start through Steam finds the same shaders as any other start.

## Measured

Without the game, on a Core i7-12700K with an RTX 4070 SUPER (driver 621.47), version 01.000.000 of the game. This was on December 27, when the [longer list](../../drop_in/pipelines/long/README.md) still had 4,019 shaders and 1,236 graphics pipelines:

| | The kit's list | The longer list |
| --- | ---: | ---: |
| Shaders | 758 | 4,019 |
| Graphics pipelines | 232 | 1,236 |
| Preparation with empty caches | 14 s | 94 to 100 s |
| Most memory while preparing | 1.0 GB | 3.6 to 4.0 GB |
| Memory after a start that creates the whole list | 0.56 GB | 2.2 GB |
| Memory after a start with `KYTY_LIST_PREPARED=1` | 0.33 GB | 1.35 GB |

- **First use of a pipeline** with `KYTY_LIST_PREPARED=1`: 0.3 ms on average over all 2,644 compute pipelines of the longer list, 4.6 ms for the slowest.
- **Threads:** 18 instead of 10 threads needed 79 instead of 94 seconds, and 0.8 GB more memory.
- **A new kit with the same shaders:** 3.3 seconds with today's list. The driver has them all by then.
- **Space after 30 seconds:** the launcher could go on 0.2 seconds later. 1,548 shaders and 219 pipelines were kept, and the next start prepared the rest in 76 seconds.
- **The list today:** 3,782 shaders and 1,430 graphics pipelines, 136 and 44 of them [predicted](#predicted-entries). With empty caches it takes 97 seconds, and nothing fails. 263 shaders and 236 pipelines came on December 31, from play in Shattered Rise and up to the first boss. Before that, one session of two minutes there waited 2.9 seconds in all for shaders, 0.34 seconds for the slowest. 794 entries from the other port's list were in a form that this renderer never asks for, so they were removed. 158 that our own runs recorded were added. Preparing the list of December 28 with empty caches took 88 seconds and 2.9 GB of memory.
- **Left out:** 74 shaders of the longer list. Their code is not in the files of this version of the game.

## Predicted entries

Most of what an area still lacks is not new. It is a known shader or pipeline in another form. Two of these forms can be told in advance:

- **Compute shaders whose empty slot is filled later.** When a texture is missing, the renderer builds the shader for an empty slot. When the game puts a texture with whole numbers there, that is another form. Shaders of one family have the same slots at the end, so what happened to one of them happens to its relatives. A form is predicted when at least two relatives, and a tenth of all shaders with these slots, have it.
- **Pipelines that draw into a scene picture of 16 bits a channel.** The list knew many pipelines only with the packed format of 11, 11 and 10 bits. The state is the same otherwise.

To test the rules, they got the list as it was before December 31, and the shaders and pipelines that were needed later were the answer:

| | Predicted | Needed later | Share of all that was needed |
| --- | ---: | ---: | ---: |
| Compute shaders | 166 | 34 | 34 of 142 |
| Graphics pipelines | 131 | 89 | 89 of 236 |

One session had waited 2.66 seconds for single shaders that took 0.1 seconds or more. 1.87 seconds of that were predicted ones. What did not work: buffers in place of textures, pixel shaders by the first rule (19 of 296 pipelines), and new combinations of known parts (25 of 4,478).

Shaders that no list has seen in any form cannot be told this way. They are still built when the game first needs them. The predicted entries have been built without the game. No session has been played with them yet.

## Build

1. Follow step 1 of [Rebuild RC3](../pc-kit-rc3/README.md#rebuild-rc3) up to and including `renderer.patch`.
2. Apply [prepare-shaders.patch](prepare-shaders.patch) at the same archive root with `git -c core.autocrlf=false apply --whitespace=nowarn`. It also applies on top of the [renderer fixes](https://github.com/HammerD72/Saros-Recomp/pull/8).
3. Run `build.py`, `check.py` and `check_shader.py` as described there.

The list names shaders by their hash. Their code comes from the player's own game files, through the [shader reader](../../drop_in/shader_code/README.md).

## Sources

The idea to do this once, before the first start, is from [Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot). No code was taken from it.
