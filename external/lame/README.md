# LAME 4.0, as Phazite builds it

[LAME](https://lame.sourceforge.io) is the MP3 encoder that writes what Phazite exports as MP3
(`src/player/project/Mp3Writer.cpp`). This folder holds the encoder's files from its release 4.0 (July 11, 2026), as its
makers released them. Don't change them: a fault of LAME's is worked around in Phazite's own code, or waits for a release
that fixes it.

They are here as plain files, and not as a submodule like the rest of `external/`, because LAME's makers keep no git
repository: they publish archives on SourceForge.

| | |
|---|---|
| Archive | `lame-4.0.tar.gz`, from <https://sourceforge.net/projects/lame/files/lame/4.0/> |
| Its SHA-256 | `3df5124d5ad3a98312ffd7ba6a9b36230e4f8a3e66d3ce0f425e336c32d216eb` |
| License | The GNU Library General Public License, version 2 or later (`COPYING`); a few files have terms of their own, which their first lines state |
| What is here | `COPYING`, `include/lame.h`, and `libmp3lame/` with its `vector/` |
| What is left out | The `lame` program, the decoder and its interface (`mpglib/`, `libmp3lame/mpglib_interface.c`), the assembler for 32-bit processors (`libmp3lame/i386/`), the documentation, the tests and what builds LAME alone |

`CMakeLists.txt` compiles them as `phazite_lame`, with what LAME's `configure` would say of the system given there.

## Why 4.0, and not the newest

Measured on December 28, 2026, over 16 short stretches of music at 128, 192, 256 and 320 kbit/s. At its quality setting 4,
LAME 4.0 adds as little noise that the ear could hear as LAME 3.100, the release of 2017 that many programs still use, in
a third of the time. LAME 4.1 (December 9, 2026) adds 0.7 to 3 dB more: at constant bit rates it leaves 11 to 16 % of the
room in each file unused, where 4.0 leaves 5 %. `docs/design/projects-saving-export.md` has the numbers.

## Moving to another release

1. Compare it with this one on real music first, at the bit rates Phazite offers.
2. Take its archive from LAME's page on SourceForge, check it against the sums shown there, and put the same files here.
3. See whether `libmp3lame/`'s list of files, `configMS.h` or `configure.ac` changed, and change `CMakeLists.txt` to match.
4. Change the version, the sum and the date here, in `resources/licenses/notices.json` and in `docs/third-party.md`.
5. Commit it with `git -c phazite.allowSubmoduleBump=true commit -F <file>`: the pre-commit hook refuses any other change in
   `external/`.
