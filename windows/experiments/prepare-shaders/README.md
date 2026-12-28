# Prepare the shaders before the game starts

A patch for the performance renderer of [PC Kit v0.4.0 RC3](../pc-kit-rc3/README.md). With it, the launcher can build all shaders on the kit's list once, before the game starts, in a process of its own and without a window. The launcher's part is [prepare_shaders.py](../../drop_in/prepare_shaders.py).

**Status: built, measured without the game, and in use in more than 80 runs of the start of the prologue on one PC** (December 27 and 28, together with the [renderer fixes](https://github.com/HammerD72/Saros-Recomp/pull/8)).

## Why

RC3 builds the shaders on its list while the game is already starting. That works for a short list. With a longer one the game is in play before the list is done, and then it waits for shaders that are still in the queue. In a test on 27 December with a list of 3,212 shaders, 17 of the 230 graphics pipelines from the kit's own list were still missing 78 seconds after the start. With the kit's list alone (758 shaders) everything was ready after 13 to 15 seconds.

## What it does

- The renderer gets one more function, `KytyPrepareShaders` ([KytyPrepare.h](prepare-shaders.patch)). It opens the graphics card without a window and works through the list with the same code as a start of the game.
- The results go where the next start looks for them: `PPSA07631.shaders` and `PPSA07631.bin` in the installation's `play/_PipelineCache`, and the graphics driver's own cache.
- The launcher remembers for which renderer, list, settings and graphics driver it was done, and does it again only when one of them changes.
- A failure never keeps the game from starting. After two failures with the same files the launcher leaves the step out.
- When everything is prepared, the launcher tells the renderer so with `KYTY_LIST_PREPARED=1`. The renderer then no longer creates every pipeline of the list at the start and keeps it, but creates each one when the game first uses it. The driver has it in its cache, so that takes a fraction of a millisecond, and the game needs less memory.
- With that setting it also sends `KYTY_ASYNC_COMPUTE=0`. RC3 leaves a compute shader that looks like a particle effect out of the frame until its pipeline exists, and drops its work for good when the game asks for it only once. The shaders that unpack the scenery look like that too. When pipelines are created at their first use, the first upload of the scenery was therefore lost every time: walls were missing, or came and went with the distance. Found on December 28. Before, the big walls beside the first gate were missing in 3 of 3 runs, after loading a saved game and restarting the cycle. With the setting they were there in 2 of 2. Patch 41 of the renderer fixes corrects the rule itself.
- A start without this step works as before. `KYTY_PREPARE_THREADS` sets the number of threads for the preparation. The default is half of the processor's threads.

## Measured

Without the game, on a Core i7-12700K with an RTX 4070 SUPER (driver 621.47), version 01.000.000 of the game:

| | The kit's list | The [longer list](../../drop_in/pipelines/long/README.md) |
| --- | ---: | ---: |
| Shaders | 758 | 4,019 |
| Graphics pipelines | 232 | 1,236 |
| Preparation with empty caches | 14 s | 94 to 100 s |
| Most memory while preparing | 1.0 GB | 3.6 to 4.0 GB |
| Memory after a start that creates the whole list | 0.56 GB | 2.2 GB |
| Memory after a start with `KYTY_LIST_PREPARED=1` | 0.33 GB | 1.35 GB |

- **First use of a pipeline** with `KYTY_LIST_PREPARED=1`: 0.3 ms on average over all 2,644 compute pipelines of the longer list, 4.6 ms for the slowest.
- **Threads:** 18 instead of 10 threads needed 79 instead of 94 seconds, and 0.8 GB more memory.
- **Space after 30 seconds:** the launcher could go on 0.2 seconds later. 1,548 shaders and 219 pipelines were kept, and the next start prepared the rest in 76 seconds.
- **Left out:** 62 shaders of the longer list. Their code is not in the files of this version of the game.

## Build

1. Follow step 1 of [Rebuild RC3](../pc-kit-rc3/README.md#rebuild-rc3) up to and including `renderer.patch`.
2. Apply [prepare-shaders.patch](prepare-shaders.patch) at the same archive root with `git -c core.autocrlf=false apply --whitespace=nowarn`. It also applies on top of the [renderer fixes](https://github.com/HammerD72/Saros-Recomp/pull/8).
3. Run `build.py`, `check.py` and `check_shader.py` as described there.

The list names shaders by their hash. Their code comes from the player's own game files, through the [shader reader](../../drop_in/shader_code/README.md).

## Sources

The idea to do this once, before the first start, is from [Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot). No code was taken from it.
