# Renderer fixes after RC3

Twenty patches for the performance renderer of [PC Kit v0.4.0 RC3](../pc-kit-rc3/README.md). They go after four kinds of reports: the picture stops while the process stays open, the graphics device is lost, textures are missing or wrong, and a rare crash while loading.

**Status: built and checked, not yet tried in the game.** The series builds with the documented toolchain and passes the renderer's ABI, visibility shader and shader generation checks. The problems were found by reading the code and the fixes of two related projects. Nobody has confirmed yet that a report goes away with these patches. There was no AMD card to test on.

| Patch | What it changes | Report | Setting for the old way |
| --- | --- | --- | --- |
| [01](01-never-wait-in-a-completion.patch) | Two renderer threads no longer end up waiting for each other, in two places where they could | Picture stops | `KYTY_DEFER_INVALIDATION=0`, which also turns 07 off |
| [02](02-texture-behind-a-stale-one.patch) | A texture is shown even if the game's table still names an older one in the same memory | Missing textures | `KYTY_STALE_TABLE_TEXTURES=0` |
| [03](03-tables-of-each-shader-stage.patch) | Each shader stage of a draw keeps its own list of changed table textures | Wrong textures | |
| [04](04-images-by-serial.patch) | A texture that was found earlier is not mistaken for a newer one that took its place in the cache | Wrong textures | `KYTY_IMAGE_SERIALS=0` |
| [05](05-levels-an-image-can-hold.patch) | An image gets no more mip levels than it can hold, so uploads no longer write past its memory | Device lost | `KYTY_LIMIT_IMAGE_LEVELS=0` |
| [06](06-keep-replaced-images.patch) | An image that is replaced during a draw stays alive until the GPU has finished with it | Device lost | `KYTY_SETTLE_IMAGES=0` |
| [07](07-image-over-written-back-memory.patch) | An image starts from the bytes the last one left in memory, not from an older copy | Wrong textures after a respawn | `KYTY_IMAGE_WRITTEN_BACK=0` |
| [08](08-buffers-see-written-back-images.patch) | Buffers notice that an image was written back to their memory | Wrong textures | `KYTY_WRITE_BACK_MARKS_PAGES=0` |
| [09](09-integer-textures-in-a-table.patch) | Integer textures in the table of all textures are read instead of left empty | Fog drawn as flat boxes | `KYTY_TABLE_INTEGER_TEXTURES=0` |
| [10](10-limit-the-wait-for-a-screen-image.patch) | The wait for a free window image ends after a quarter of a second and leaves out one frame | Picture stops | `KYTY_PRESENT_ACQUIRE_TIMEOUT_MS=0` |
| [11](11-import-only-while-guarded.patch) | Game memory is only handed to the GPU while the game's writes to it are held back | Random crash while loading | `KYTY_IMPORT_GUARD_RETRY=0` |
| [12](12-log-a-lost-device.patch) | Log: what the driver knows about a lost device, and which work was unfinished | Device lost | `KYTY_DEVICE_FAULT=0` |
| [13](13-log-empty-textures.patch) | Log: which table textures are left empty, and why | Missing textures | |
| [14](14-log-a-freeze.patch) | Log: what the game waits for when no frame has come for ten seconds | Picture stops | `KYTY_FREEZE_REPORT_SECONDS=0` |
| [15](15-run-writes-past-metadata.patch) | A compute job that writes more than an old image's metadata always runs. RC3 takes it for a clear of that metadata and leaves it out | Missing effects, device lost | `KYTY_RUN_PAST_METADATA=0` |
| [16](16-keep-newer-memory.patch) | An image that goes back to game memory no longer covers what was written there after it | None known | `KYTY_KEEP_NEWER_WRITES=0`, which also turns 17 off |
| [17](17-buffer-keeps-newer-writes.patch) | An image that is copied into a buffer no longer covers what was written there after it | Device lost | `KYTY_BUFFER_KEEPS_NEWER_WRITES=0` |
| [18](18-metadata-in-unmapped-memory.patch) | A texture whose metadata lies in unmapped memory no longer ends the game | Game closes, "failed to read color metadata" in the log | |
| [19](19-keep-shared-memory.patch) | Old copies are no longer stored over memory that the game and the GPU share | None known | `KYTY_KEEP_SHARED_MEMORY=0` |
| [20](20-mark-pages-before-import.patch) | Handing memory to the GPU no longer undoes what the game writes there at that moment | Random crash while loading | `KYTY_IMPORT_PREPARE_WRITES=0` |

Each setting goes into the kit's `windows/drop_in/performance-environment.json`, next to the other `KYTY_` settings. With them one build can be compared with and without each change.

## The ones that fit the reports best

**Patch 01, picture stops.** The RC3 notes describe a run that stopped producing frames while the process stayed open. RC3 has a way to end up exactly there. A label that the GPU has completed is written by a separate thread. That thread waited for the texture cache's lock, and for the graphics thread if the label lies in an image that is still to be read back. The graphics thread can be waiting for that same thread in both situations, and then neither goes on. With the patch the label thread waits for neither. The log line `[kyty-completion]` tells when it stepped in, and whether RC3 would have stopped there.

**Patch 02, missing textures.** The game keeps old entries in its table of all textures. While such an entry held an image, a new texture of another size at the same address was refused and drawn as an empty one. That fits the missing textures on the main character, but it has not been matched to them yet.

**Patches 03 and 04, wrong textures.** Both are about textures that a table keeps from one draw to the next. When the vertex and the pixel stage of a draw both had such tables, the vertex stage went through the pixel stage's list of changes. Its own changes were lost. And a kept texture was only known by its place in the cache. That place goes to the next new image when the old one is destroyed, and the table then showed the new image instead.

**Patch 17, device lost.** Saros keeps the work queue of its geometry culling in memory that a picture covers too. When the renderer copied that picture into the queue's buffer, it covered newer entries. The GPU then never finished, and the driver gave up. KytyPS5 ran into this on the lift ride into Shattered Rise. RC3 copies pictures the same way.

**Patches 11 and 20, random crash while loading.** Saros crashed once in 102 launches, while it was building its navigation mesh. To share memory with the GPU, the renderer imports it into Vulkan. That import reads the first byte of every 4 KB page and writes it back (seen on Windows 11 with an RTX 4070 SUPER). If the game writes that byte in between, its write is undone. The bad address in the crash fits that: it was the first thing on such a page, only its lowest byte was wrong, and 35 imports had just been logged. RC3 makes the game wait during an import, but about 3 in 100 went ahead without that, most of them in the busy part of loading where the crash was. Patch 11 puts those off until the game can wait. Patch 20 prepares the pages first. In a test without the game that left about one in a hundred of the lost writes, and the import itself was about ten times faster. This is the best lead, not a proven cause: the crash has not come back since, not even in ten launches without the guard.

Patches 16 and 19 close other gaps where old bytes could land on newer ones in game memory. Neither has been matched to a report.

## Build

1. Follow step 1 of [Rebuild RC3](../pc-kit-rc3/README.md#rebuild-rc3) up to and including `renderer.patch`.
2. Apply the patches of this directory in order at the same archive root:

   ```powershell
   Get-ChildItem <this directory>/*.patch | Sort-Object Name | ForEach-Object { git -c core.autocrlf=false apply --whitespace=nowarn $_.FullName }
   ```

3. Run `build.py`, `check.py` and `check_shader.py` as described there, and use the resulting `build/kyty_gpu.prx` as the performance renderer.

Apply 01 before 07, 02 before 13, 03 and 04 before 06, 01, 07 and 08 before 16, and 16 before 17. The others do not depend on each other. 07 needs 01 because it waits for the thread that 01 keeps from getting stuck.

## What to send with a report

`last-game.log`. The lines that start with `[freeze]`, `[lost-device]`, `[kyty-table-texture]`, `[kyty-completion]`, `[kyty-metadata]`, `[kyty-write-back]` and `[present]` come from these patches. So do some of the lines that start with `[HACK]` and `[alias-import]`.

## Sources

The renderer and these patches are under the [GPL-2.0](../../renderer/licenses/Kyty-GPL-2.txt).

- 01, 02, 03, 04, 08 and 15 are ports from [simnJS/AnyPS5](https://github.com/simnJS/AnyPS5), the project this renderer comes from. By Simon unless another name is given:
  - 01: [de0fa047bb](https://github.com/simnJS/AnyPS5/commit/de0fa047bb)
  - 02: [9d99768ff7](https://github.com/simnJS/AnyPS5/commit/9d99768ff7)
  - 03: a part of [197579f015](https://github.com/simnJS/AnyPS5/commit/197579f015)
  - 04: the rest of it, [4f7b92dcf7](https://github.com/simnJS/AnyPS5/commit/4f7b92dcf7), [92ecd184de](https://github.com/simnJS/AnyPS5/commit/92ecd184de) by Jan Šlégl and [fa97eb80fd](https://github.com/simnJS/AnyPS5/commit/fa97eb80fd) by mjnhbg3
  - 08: [3426a61f5c](https://github.com/simnJS/AnyPS5/commit/3426a61f5c)
  - 15: [3c49f55b5c](https://github.com/simnJS/AnyPS5/commit/3c49f55b5c) by Jan Šlégl and [d666504209](https://github.com/simnJS/AnyPS5/commit/d666504209), changed so that the metadata still counts as cleared
- 05 and the first half of 06 are based on [8b4e147](https://github.com/yumlevi/KytyPS5/commit/8b4e147) and [7311820](https://github.com/yumlevi/KytyPS5/commit/7311820) by CarRamRod-963 in yumlevi/KytyPS5.
- 16 follows [bd2c432774](https://github.com/simnJS/AnyPS5/commit/bd2c432774) by mjnhbg3 in simnJS/AnyPS5 and [07e1973](https://github.com/yumlevi/KytyPS5/commit/07e1973) by CarRamRod-963 in yumlevi/KytyPS5.
- 17 follows [947905061](https://github.com/yumlevi/KytyPS5/commit/947905061) and [07e1973](https://github.com/yumlevi/KytyPS5/commit/07e1973), and 18 follows [186b065](https://github.com/yumlevi/KytyPS5/commit/186b065), all by CarRamRod-963.
- 07, 09 and 12 are based on [3454723](https://github.com/yumlevi/KytyPS5/commit/3454723), [7433a8c](https://github.com/yumlevi/KytyPS5/commit/7433a8c) and [9d0b0a2](https://github.com/yumlevi/KytyPS5/commit/9d0b0a2) in the same project.
- The idea for 10 is from patch 0112 of [pcportastrobot](https://github.com/imnotsharingmyname/pcportastrobot). The idea for 14 is from [Regaliant](https://github.com/SulphurS16/Regaliant), which also pointed to the import problem behind 11 and 20. No code of theirs is used.
