# shader_code

The renderer can compile the shaders of a pipeline list (`drop_in/pipelines/*.kpm`) before the game needs them. The list holds hashes and settings, so the renderer also needs the shader programs. It looks for them in the game files, but it has no Oodle decoder and Saros packs its shader libraries with Oodle.

`shader_code.exe` reads the listed programs from the player's own `.utoc`/`.ucas` files and adds them to the renderer's code store, `_PipelineCache/PPSA07631_01.000.000.code`. The launcher runs it before the game starts. It keeps the programs that are already in the store and does nothing when none are missing. If it is absent or fails, the game starts as before.

```
shader_code <paks folder> <output .code> <list .kpm> [<list .kpm> ...]
```

The store holds code from the game. Do not publish it or attach it to an issue.

## Adding scenes to the list

A shader that is not on the list still compiles when it is first drawn. The renderer records what it creates in `play/_PipelineCache/PPSA07631_01.000.000.kpm`, so a playthrough can extend the list:

```
python windows/drop_in/pipelines/merge_lists.py windows/drop_in/pipelines/PPSA07631_01.000.000.kpm <recorded .kpm>
```

## Build

The program links the [ooz](https://github.com/powzix/ooz) decoder at commit `05038060aa68f9187ae9923b2388ca8db40e58d1`, [xxHash](https://github.com/Cyan4973/xxHash) (`xxhash.h`) and zstd. With MSYS2 UCRT64 GCC, `shader_code.cpp` and `xxhash.h` in the current folder and the ooz sources in `ooz`:

```sh
for f in kraken lzna bitknit; do
  g++ -c -O2 -w -fpermissive -msse4.1 -Dmain=ooz_cli_main -include sys/stat.h -Iooz ooz/$f.cpp -o $f.o
done
g++ -std=c++20 -O2 -Wall -Wextra -municode -static -s shader_code.cpp kraken.o lzna.o bitknit.o -lzstd -o shader_code.exe
```

Pass the result to the kit assembler with `--shader-code shader_code.exe`.

## License

GPL-3.0-or-later, because of ooz. It is a separate program for that reason: it exchanges files with the launcher and the renderer and shares no code with them. A release that contains it must offer this folder and the ooz sources, and include the GPL-3.0 text and the xxHash and zstd notices (`--shader-code-notices`).
