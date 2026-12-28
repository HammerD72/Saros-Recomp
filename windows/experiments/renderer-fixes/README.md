# Renderer fixes after RC3

Forty-three patches for the performance renderer of [PC Kit v0.4.0 RC3](../pc-kit-rc3/README.md). They go after five kinds of reports: walls, characters or other things are missing or flicker, the picture stops while the process stays open, the graphics device is lost, textures are missing or wrong, and a rare crash while loading. Others take away places where the renderer itself ends the game.

**Status: built, checked, and tried at the start of the prologue on one PC** (Windows 11, i7-12700K, RTX 4070 SUPER). The series builds with the documented toolchain and passes the renderer's ABI, visibility shader and shader generation checks. On December 27 and 28 it ran the game 89 times, up to 22 minutes long, most of them with the PS5's quality levels and 5 of them with all 43 patches. What came up is described under [First runs in the game](#first-runs-in-the-game). Later parts of the game, long sessions and AMD cards have not been tried, and nobody has confirmed yet that a report goes away with these patches.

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
| [21](21-labels-when-the-work-is-done.patch) | The game sees the mark for finished GPU work when the GPU has done that work, not when the renderer has recorded it. **Off until you switch it on**, because it changes the timing of every frame. RC3 has a setting of this name, but its marks still came early | Device lost, wrong pictures | On with `KYTY_LABELS_AT_COMPLETION=1` |
| [22](22-nothing-to-read-back.patch) | Freeing a buffer when video memory runs short no longer ends the game when there is nothing to read back from it | Game closes, "Not implemented (!DownloadBufferMemory" in the log | |
| [23](23-full-image-heap.patch) | When the renderer's heap for table textures is full, what no longer fits is drawn without it | Game closes, "image heaps exceed" in the log | |
| [24](24-code-pages-for-the-walkers.patch) | Code that the renderer generates gets memory pages of its own, not pages of the C runtime's heap. In AnyPS5 such a page lost its right to run while a game ran | Random crash | |
| [25](25-keep-buffers-in-use.patch) | When video memory is short, a buffer that shaders reach only by address is kept while they use it. RC3 freed it after one or two seconds, but it looks for such use only every two to four seconds. The next read then gave zeros | Wrong or missing picture parts for a moment | |
| [26](26-later-memory-limits.patch) | Video memory counts as short only when little of it is left. **Off until you switch it on**, because nobody has measured yet how much Saros frees | Stutter on cards with 8 to 12 GB | On with `KYTY_LATE_MEMORY_LIMITS=1` |
| [27](27-gpu-results-next-to-writes.patch) | What a shader wrote through an address is no longer lost when the game writes to a page next to it. Only the first such write to a page still can be | Missing or flickering things | `KYTY_SPARE_NOTED_PAGES=0` |
| [28](28-tell-the-heap-about-copies.patch) | When a copy of a depth, stencil or compressed image is released, shaders no longer go on reading it through the heap for table textures | Device lost, wrong textures | |
| [29](29-grow-images.patch) | When something asks for more layers than a stored image has, the image grows and keeps what the GPU drew into it. Before, it was thrown away and loaded again from older data | Missing or old picture parts | `KYTY_GROW_IMAGES=0` |
| [30](30-follow-shared-masks-once.patch) | The shader translator follows each part of a condition only once. Before, the work doubled with every test in a row, and one pixel shader of the game never got through | Picture stops, or something stays invisible | |
| [31](31-one-missing-instruction.patch) | The shader translator knows one more instruction, `V_CMPX_NGE_F16`. Twelve compute shaders of the game use it | Game closes, "unsupported decoded instruction in CFG" in the log | |
| [32](32-clean-up-behind-a-stop.patch) | When `KYTY_FALLBACKS=1` leaves out a shader, what it had taken on the way is given back | None. Only for that setting, see below | |
| [33](33-look-for-blocks-once.patch) | On NVIDIA cards, large compute shaders are ready much sooner: the slowest one in 0.2 s instead of 9 s. The shaders themselves stay the same | Stutter, or a wait of seconds, when something new appears | |
| [34](34-give-pages-back-one-by-one.patch) | Memory with GPU results goes back to the game page by page. RC3 could hold back a page for ever because of the page beside it | Picture stops | `KYTY_RELEASE_SINGLE_PAGES=0` |
| [35](35-buffers-without-a-valid-description.patch) | A shader that reads a buffer whose description the game has not filled in yet gets zeros, instead of ending the game | Game closes, "buffer descriptor has reserved dst_sel" in the log | `KYTY_RESERVED_SELECTOR_READS_ZERO=0` |
| [36](36-never-hang-over-a-page.patch) | If the game asks for the same page over and over and never gets it, the log says what is noted about the page, and the page is given back by force | Picture stops, two threads at full load | `KYTY_BREAK_ENDLESS_FAULTS=0` |
| [37](37-save-the-journal-when-the-game-stops.patch) | Log: the renderer's record of its memory writes is saved as well when the game stops because one of its own commands is damaged | Game closes while loading, "not a WRITE_DATA packet" in the log | |
| [38](38-write-pictures-back-without-a-stop.patch) | When graphics memory runs short, large pictures go back to game memory a few at a time and by four threads, instead of up to twenty at once by one | A stop of 0.1 to 0.3 seconds now and then | `KYTY_SHARE_WRITE_BACKS=0`, `KYTY_SPREAD_WRITE_BACKS=0` |
| [39](39-later-memory-limits.patch) | The later memory limits of 26 are on. RC3 calls a card with 12 GB short of memory from 5.2 GB on, and Saros needs 6 to 8 GB | The same, and data that is thrown out and loaded again all the time | `KYTY_LATE_MEMORY_LIMITS=0` |
| [40](40-visibility-results-before-their-label.patch) | The results of the GPU's visibility tests are in game memory before the mark that says they are ready. RC3 wrote the mark first, and the game read the counts of older frames | Characters or things vanish for single frames | `KYTY_COUNTERS_BEFORE_LABELS=0` |
| [41](41-leave-out-simulations-only.patch) | Only particle effects are left out of the picture while their shader is compiled. RC3 took the shaders that unpack the scenery for particle effects too, and what they had to do in a level's first upload was lost | Walls and other scenery are missing, or come and go with the distance. Seen with the shader preparation of #11 only, see below | `KYTY_ASYNC_COMPUTE=3` |
| [42](42-keep-borderless-borderless.patch) | A borderless window stays a window. Before, the graphics driver could take the whole screen for itself | Black screen when switching to another window | `KYTY_EXCLUSIVE_FULLSCREEN=1` |
| [43](43-what-the-system-still-writes.patch) | Windows can go on filling memory with a file after the GPU has copied that memory. This is noticed now, and the copy is made again | Wrong scenery or textures after a level was loaded over another one. It happens, but it has not been matched to a report | `KYTY_WATCH_SYSTEM_WRITES=0` |

Each setting goes into the kit's `windows/drop_in/performance-environment.json`, next to the other `KYTY_` settings. With them one build can be compared with and without each change.

## The ones that fit the reports best

**Patch 41, missing walls.** RC3 leaves a compute shader out of the frame until its pipeline exists if it looks like a particle effect. But it judges by the outside: 64 threads in a row, a long program, buffers written, some atomic operation. The two shaders that unpack the scenery into graphics memory fit that as well. If their pipelines are not there at their first job, that job is thrown away for good. It holds the coarse version of everything in the level. The fine version is only loaded for what is near, so walls come and go, or are missing until the game is closed.

RC3 creates the pipelines on its list while the game starts. In the one run looked at, these two were ready in time, so **this has not been seen in plain RC3**. It can happen there when they are not, for example at the first start after a new graphics driver. With the [shader preparation](https://github.com/HammerD72/Saros-Recomp/pull/11), which creates pipelines at their first use, it happened every time: after loading a saved game and restarting the cycle, the big walls beside the gate were missing in 3 of 3 runs. With this patch or with `KYTY_ASYNC_COMPUTE=0`, which also works in plain RC3, they were there in 5 of 5. The hall of the saved game had torn walls with light falling through, and is whole now.

**Patch 40, a character that vanishes for a moment.** The game asks the GPU how much of the character was visible, and does not draw what was hidden. It read the answer too early. Standing in the first hall for 39 seconds, the body was missing in 45 single frames. With the patch it was missing in none, standing and running.

**Patch 01, picture stops.** The RC3 notes describe a run that stopped producing frames while the process stayed open. RC3 has a way to end up exactly there. A label that the GPU has completed is written by a separate thread. That thread waited for the texture cache's lock, and for the graphics thread if the label lies in an image that is still to be read back. The graphics thread can be waiting for that same thread in both situations, and then neither goes on. With the patch the label thread waits for neither. The log line `[kyty-completion]` tells when it stepped in, and whether RC3 would have stopped there.

**Patch 02, missing textures.** The game keeps old entries in its table of all textures. While such an entry held an image, a new texture of another size at the same address was refused and drawn as an empty one. That fits the missing textures on the main character, but it has not been matched to them yet.

**Patches 03 and 04, wrong textures.** Both are about textures that a table keeps from one draw to the next. When the vertex and the pixel stage of a draw both had such tables, the vertex stage went through the pixel stage's list of changes. Its own changes were lost. And a kept texture was only known by its place in the cache. That place goes to the next new image when the old one is destroyed, and the table then showed the new image instead.

**Patch 17, device lost.** Saros keeps the work queue of its geometry culling in memory that a picture covers too. When the renderer copied that picture into the queue's buffer, it covered newer entries. The GPU then never finished, and the driver gave up. KytyPS5 ran into this on the lift ride into Shattered Rise. RC3 copies pictures the same way.

**Patches 11 and 20, random crash while loading.** Saros crashed once in 102 launches, while it was building its navigation mesh. To share memory with the GPU, the renderer imports it into Vulkan. That import reads the first byte of every 4 KB page and writes it back (seen on Windows 11 with an RTX 4070 SUPER). If the game writes that byte in between, its write is undone. The bad address in the crash fits that: it was the first thing on such a page, only its lowest byte was wrong, and 35 imports had just been logged. RC3 makes the game wait during an import, but about 3 in 100 went ahead without that, most of them in the busy part of loading where the crash was. Patch 11 puts those off until the game can wait. Patch 20 prepares the pages first. In a test without the game that left about one in a hundred of the lost writes, and the import itself was about ten times faster. This is the best lead, not a proven cause: the crash has not come back since, not even in ten launches without the guard.

**Patches 22, 25 and 26, cards with 8 to 12 GB.** From a certain amount of video memory in use, the renderer frees what was not used for a second or two. By its formula that is about 2.6 GB on a card with 8 GB and about 5.2 GB on one with 12 GB. From a second limit, about 5 GB on a card with 8 GB, it also frees buffers that the GPU has written, and waits for the GPU each time. A note in RC3's source puts Saros at 5.5 to 6.6 GB. So these cards may free and reload things for most of the game. RC3 ended the game at the first written buffer that had nothing to read back (22). It also freed buffers that shaders were still reading (25). Patch 26 adds later limits, and 39 switches them on: about 5.4 GB on a card with 8 GB and 8.8 GB on one with 12 GB. With `KYTY_TEXTURE_GC_LOG=1` the log says every ten seconds how much memory is in use and how much was freed. This has not been tested on such a card yet.

**Patches 30, 31 and 33, every shader of the game.** All 35,776 different shader programs in the game's files (version 01.000) went through RC3's translator without the game. Twelve compute shaders ended it (31). Two pixel shaders never finished (30); both belong to a debug material of the engine, so the game probably never draws them. None of the fourteen is in the lists of shaders recorded so far, but those hold only about 2,500 programs. So it is open whether the game asks for them.

The same run showed which shaders take long. The kit splits the game's 64 lane compute shaders for NVIDIA cards, which have 32 lanes, and for large shaders that step looked up the same blocks again and again (33). In that run 36 shaders took between 0.4 and 11 seconds, and nine of them are in the recorded lists. For AMD cards, where this step is not needed, none took longer than 0.2 seconds. One after the other, the 16 slowest took 56 seconds, and with patch 33 they take one. The finished shaders are exactly the same as before; all of them were compared.

Patches 16 and 19 close other gaps where old bytes could land on newer ones in game memory. Neither has been matched to a report.

## First runs in the game

**One freeze, patches 34 and 36.** One run stopped after half a minute, and the report of patch 14 showed why: the game's render thread asked for the same results of the GPU again and again, although all GPU work was done. RC3's code has a gap that leads there. A thread of the game may take back a group of finished pages by itself. When the GPU had written to one page of the group again, the notes of the whole group stayed, and a page behind such a note was never let through. Patch 34 closes that gap. **This is the likely cause, not a proven one:** in a test build that leaves such notes behind more often, a run with the old code did not freeze either. That is why patch 36 is there. If it happens again, the game goes on, and a line that starts with `[endless-fault]` names the state of that page.

**One stop with ray tracing, patch 35.** With `r.RayTracing=1` one run ended after half a minute, because a shader ran before the game had filled in the description of one of its buffers.

**A second freeze, still open.** With ray tracing on, another run stopped after 40 seconds. There the GPU itself did not finish its work. RC3's profile has ray tracing off. Better leave it off for now.

**A stop of 0.1 to 0.3 seconds, patches 38 and 39.** On the same spot of the test route the game stood still in every run. Above 5.2 GB in use the renderer wrote pictures of 30 to 40 MB back to game memory, up to twenty at once, while the frame waited. It also released about 650 buffers a second and loaded most of them again. With both patches the longest frame of the route went from 124 to 175 ms down to 42 to 51 ms, at 59.8 FPS on average with a cap of 60.

**A crash while loading, patch 37, still open.** Four of these runs ended with "sceAgcWriteDataPatchSetAddressOrOffset: not a WRITE_DATA packet", three of them 25 to 35 seconds after the start and one when the cycle was restarted: a command that the game had written was damaged before it was finished. Once it came right after memory was handed to the GPU, once right after pictures were written back to game memory. With patch 37 and `KYTY_WRITE_JOURNAL=1` the next one leaves a record of what the renderer wrote there. The record holds memory of the game: look at it yourself, do not post it.

**A crash that is no fault of the renderer.** The game crashed in its own code when a test switched `r.VolumetricFog` on while it was running. A normal start does not do that.

## Build

1. Follow step 1 of [Rebuild RC3](../pc-kit-rc3/README.md#rebuild-rc3) up to and including `renderer.patch`.
2. Apply the patches of this directory in order at the same archive root:

   ```powershell
   Get-ChildItem <this directory>/*.patch | Sort-Object Name | ForEach-Object { git -c core.autocrlf=false apply --whitespace=nowarn $_.FullName }
   ```

3. Run `build.py`, `check.py` and `check_shader.py` as described there, and use the resulting `build/kyty_gpu.prx` as the performance renderer.

Apply 01 before 07, 02 and 09 before 13, 03 and 04 before 06, 01, 07 and 08 before 16, 13 before 23, 16 before 17, 04 and 25 before 26, 06 before 28, 19 before 34, 34 before 36, 01, 07, 08 and 16 before 38, 26 before 39, and 21 before 40. The others do not depend on each other. 07 needs 01 because it waits for the thread that 01 keeps from getting stuck.

## What to send with a report

`last-game.log`. The lines that start with `[freeze]`, `[lost-device]`, `[kyty-table-texture]`, `[kyty-completion]`, `[kyty-metadata]`, `[kyty-write-back]`, `[kyty-image-heap]`, `[kyty-labels]`, `[kyty-buffers]`, `[kyty-memory]`, `[buffer-gc]`, `[endless-fault]`, `[system-writes]` and `[present]` come from these patches. So do some of the lines that start with `[HACK]` and `[alias-import]`.

## A setting to try without these patches

RC3 can leave out a draw or a compute job whose shader it cannot translate, and ignore registers it does not know, instead of ending the game. On Windows that is switched off. `KYTY_FALLBACKS=1` switches it on, and the log then has a `[HACK]` line for what was left out. In a test without the game it caught such stops in this build. In the runs of December 27 it was on several times and did no harm. Patch 32 makes it clean up behind itself. It is worth a try when the game closes and the log says `--- Error ---` or `--- Fatal Error ---` next to a shader.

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
- 21 follows [bb3d85345e](https://github.com/simnJS/AnyPS5/commit/bb3d85345e), [c555f316f6](https://github.com/simnJS/AnyPS5/commit/c555f316f6), [28a186918e](https://github.com/simnJS/AnyPS5/commit/28a186918e) and [093352ab0e](https://github.com/simnJS/AnyPS5/commit/093352ab0e), 22 follows [a33496d87e](https://github.com/simnJS/AnyPS5/commit/a33496d87e), all by Simon in simnJS/AnyPS5. 23 follows [1534655d24](https://github.com/simnJS/AnyPS5/commit/1534655d24) by Ryongen, 24 is [9f1a045661](https://github.com/simnJS/AnyPS5/commit/9f1a045661) by Celegans12 and 25 is [7fd679c816](https://github.com/simnJS/AnyPS5/commit/7fd679c816) by Jan Šlégl, all in the same project. 31 is [7e901e1546](https://github.com/simnJS/AnyPS5/commit/7e901e1546) by Simon, who took it from flo/kyty. For 26, that project's [c32d5369b7](https://github.com/simnJS/AnyPS5/commit/c32d5369b7) by slopgobblercobbler and [1ca1a55355](https://github.com/simnJS/AnyPS5/commit/1ca1a55355) by Simon showed the way; the limits are our own. 27 fixes the problem that [db3ced5077](https://github.com/simnJS/AnyPS5/commit/db3ced5077) by Simon describes, in another way. 28 is based on [76dd61ae48](https://github.com/simnJS/AnyPS5/commit/76dd61ae48) by ThiagoShade in the same project, 29 on [33610b9d09](https://github.com/simnJS/AnyPS5/commit/33610b9d09) and [1eea769add](https://github.com/simnJS/AnyPS5/commit/1eea769add) by Jan Šlégl.
- The idea for 10 is from patch 0112 of [pcportastrobot](https://github.com/imnotsharingmyname/pcportastrobot). The idea for 14 is from [Regaliant](https://github.com/SulphurS16/Regaliant), which also pointed to the import problem behind 11 and 20. No code of theirs is used.
