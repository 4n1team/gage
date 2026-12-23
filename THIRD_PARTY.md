# Third-party parts

| Part | Where | Licence |
|---|---|---|
| Jersey 10 (Soft Type Project Authors) and Silkscreen (The Silkscreen Project Authors), drawn into pixel-font atlases | src/assets/jersey_*.png/txt, silk_8.* | SIL Open Font License 1.1 (LICENSES/OFL-1.1_Jersey10_Silkscreen.txt) |
| Liberation Sans (Red Hat / Google), converted to a bitmap table | src/core/ng_font.h | SIL OFL 1.1 (LICENSES/OFL-1.1_Liberation.txt) |
| Qt 4.7.4 for Symbian | linked from the phone's own firmware, not shipped | LGPL (dynamic linking) |
| Symbian^3 SDK headers and import libraries | build time only, not shipped | Symbian / EPL terms of the SDK |
| Function-name table | src/db/names.db, installed with the app | see "Function-name table" below |
| puff 2.3 by Mark Adler (zlib, contrib/puff), adapted | parts of src/core/ng_zlib.c | zlib licence (LICENSES/zlib_puff.txt) |
| Brick Attack 6.7 (binary) | src/bundle/BrickAttack.zip | our own game, shipped as a binary; not part of the GPL source in this archive. Its phone pictures come from Wikimedia Commons photos (LICENSES/BrickAttack_photo_credits.txt) |

## Function-name table

`names.db`, and the function names used in `src/core`: library names, export ordinals and function names needed to run games
built for Series 60. Extracted with our own script from the import libraries of Nokia's Series 60 SDK 1.2 for Symbian OS
(2003). Names not needed by the program are replaced with a placeholder. The package contains no Nokia libraries, headers or
program code. We claim no rights in these names, and our GPL licence does not cover them. Not affiliated with or endorsed by
Nokia.

## Our own parts

Apart from the parts listed above, everything else (src/app, src/core, build scripts) is ours, GPL-3.0 (LICENSE).
The pictures and sounds in src/skin, src/skins and src/assets are not covered by the GPL: see NOTICE.md.
`gage_cry.wav`: synthesised by us with Qwen3-TTS VoiceDesign (Apache-2.0) from a text description, then processed. No voice sample
and no Nokia recording used.
The package contains no games, no firmware and no keys.
