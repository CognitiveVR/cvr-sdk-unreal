# zstd 1.5.7, compression only

The pose stream compresses each block with zstd (codec 1 of the pose block format). This folder holds one source file and the public headers, generated from the zstd 1.5.7 release (`zstd-1.5.7.tar.gz`, SHA-256 `eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3`). Licence: BSD (`LICENSE`), or GPLv2 at your option.

- `zstd.c`: the `lib/common` and `lib/compress` sources in one file. It is single-threaded and has no decompressor, legacy formats, dictionary builder or assembly. Its settings are in `generate/zstd-c3d-in.c.in`.
- `zstd.h`, `zstd_errors.h`: zstd's public headers, unchanged except that each includes `c3d_zstd_prefix.h` first.
- `c3d_zstd_prefix.h`: renames every external symbol `X` to `c3d_X`. That way this copy can't clash with another zstd linked into the same game, whether from the engine, another plugin, or a platform library.

## Updating

1. Download and unpack a zstd release.
2. Run `python -I generate/gen_zstd.py <zstd source dir>`.
3. Compile the new `zstd.c` once with MSVC (`cl /c /O2 zstd.c`) and run `dumpbin /symbols zstd.obj > syms.txt`.
4. Run `python -I generate/gen_zstd.py <zstd source dir> syms.txt`. This refreshes `generate/symbols.txt` and the prefix header.
5. Check that `dumpbin /symbols` on a fresh build lists no `External` symbol without the `c3d_` prefix, other than compiler-generated `__` and `??_C@` symbols.
6. Update the version and checksum above.
