# fr-062: the cube, production data

`fr-062.pak` is the data package of the released production **fr-062: the cube**, byte for byte as shipped in the scene.org party
release (Farbrausch, The Ultimate Meeting 2009). It is the `sDemoPackFile` of the original `wz4player` (see `doc/REFERENCE.md`):

| entry | content |
|---|---|
| `fr-062_merged2.wz4` | the werkkzeug4 project of the production (byte-identical to `fr-062_party.wz4` of the released data) |
| `txt_fr.wz4tex`, `txt_062.wz4tex`, `txt_cr_0` … `txt_cr_5.wz4tex` | the pre-rendered text overlays (8-bit intensity textures) |
| `sopho (edited).ogg` | the music, "sopho" by paniq (Ogg Vorbis, 44.1 kHz stereo, 215.97 s) |
| `wz4file.txt` | the name of the project file, as the original player expects it |

`readme_original.txt` is the readme of the released data, unchanged.

## License

Farbrausch released the project files, music and data files of fr-062 under the
**Creative Commons Attribution-ShareAlike 3.0** license:

> This directory contains the project files, music and data files for fr-062: the cube. The wz4 file used to create the text overlays is
> included as well (but not the font used). All are released under a CC-BY-SA 3.0 license.

License: <https://creativecommons.org/licenses/by-sa/3.0/> (`third_party/licenses/the_cube-DATA-LICENSE.txt`).
Anything derived from this data (decoded or converted copies, screenshots, recordings of the production) is distributed under the same
license, with this attribution.

## Credits (from the original readme)

* chaos: code, the idea, most of the scenes
* paniq: music ("sopho", from an old album)
* fiver2: made everything a lot prettier
* ryg: code, tweaked a bit
* kb: code, the text overlays

Released source: <https://github.com/farbrausch/fr_public/tree/original/altona_wz4/demos/the_cube>.

## Derived material

`tests/data/reference/` holds downscaled stills (640x360) of a recording of the original production; they are derived from the data above and
are distributed under the same CC-BY-SA 3.0 license. The Windows executable of the production is not part of this repository.

## Integrity

`MANIFEST.sha256` holds the SHA-256 of every file in this directory that must not change; the CTest `assets_manifest` verifies it.
