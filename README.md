# GΔGE 0.0.12 beta

**Your N-Gage games on a Nokia 808 PureView.**

[![Watch the ad](https://i.ytimg.com/vi/2YG_OEqmtu8/maxresdefault.jpg)](https://youtu.be/2YG_OEqmtu8)

[Watch the ad on YouTube](https://youtu.be/2YG_OEqmtu8)

GΔGE runs original N-Gage (2003-2004) games on the phone: the game's own ARM code runs on the processor, and GΔGE supplies
the old S60 system it expects (graphics, keys, sound, files). It has a game library with covers, an on-screen pad in three skins
(our own GΔGE skin, Classic and QD), and button maps per game. Made by the ΔN1 team. It is a beta: expect rough edges.

In the phone's menu the app is called **GΔGE**; in the list of installed applications and in folder names it is written GAGE.

**No games are included**, except our own Brick Attack. Use games you own. Copy protection is not removed or bypassed.

## Which phones
| Phone | Status |
|---|---|
| Nokia 808 PureView, Symbian Belle | **Checked on a real phone** |
| Any other Symbian phone | **Not checked** |

Symbian Anna and older, and S60 3rd edition phones: not supported.

## Install, step by step
Written for a phone that has been in a drawer for years. You need the phone, its charger, a USB cable and a computer.

1. **Charge the phone** for at least an hour. Switch it on.
2. **Set today's date and time** (Settings, then date and time). With a wrong date the phone can refuse to install.
3. **Download `GAGE_0.0.12_beta.sis` on your computer** from [Releases](https://github.com/4n1team/gage/releases).
4. **Connect the phone to the computer** with the cable. If the phone asks how to connect, choose mass storage.
   The phone appears on the computer as a drive. Copy the file onto it, then safely remove the drive and unplug the cable.
5. **On the phone, open the file manager**, find the file and tap it. Answer "Yes" or "Continue" to the questions.
6. **If the phone says it cannot install** (certificate or security message): open Settings, find the installation settings
   of the application manager, allow installing all software, turn the online certificate check off, and tap the file again.
7. **Open GΔGE** from the menu. Wait half a minute on the first start: Brick Attack is unpacked and appears in the list.
8. Tap Brick Attack to play.

The exact names of the menu items depend on the phone's language and software version.
Vibration is not confirmed to work yet, see Known issues.

Had GΔGE 0.6.x? Remove it first, the phone will not install a lower version number over it. Games and saves stay.
Settings and button maps are removed with the old app.

## Put your own game in
One folder per game in `GAGE\games\`. The empty list in GΔGE shows the exact folder on your phone:

| Your phone has | Folder |
|---|---|
| Drive E: (mass memory or memory card) | `E:\GAGE\games\` |
| No drive E:, but a card as F: | `F:\GAGE\games\` |
| No drive E: and no card | `C:\Data\GAGE\games\` (phone memory in the File manager) |

GΔGE makes the folder on its first start. Below, E: stands for the drive of your phone. Brick Attack shows the layout:

    E:\GAGE\games\BrickAttack\
        BrickAttack.app          the game itself
        BrickAttack.rsc          files that came with it
        BrickAttack_caption.rsc
        BrickAttack.aif
        MUSIC.DAT  SFX.DAT       game data
        cover.png                optional picture for the list

1. Make a folder, for example `E:\GAGE\games\MyGame\`.
2. Copy the game's .app and all its data files into it.
3. Start GΔGE again. The game is in the list.

A .zip or an original .sis of a game can be dropped into `E:\GAGE\inbox\` and GΔGE unpacks it (without drive E: into `GAGE\inbox\` next to your `games` folder).
If a game cannot be added (no free space, a damaged file, a locked card), GΔGE says why on the screen. Unpack .rar and .7z on a computer.

## New in 0.0.12
- Phones without drive E: the screens now show the folder GΔGE really uses.
- Games are found in the GAGE folders of all drives.
- If a game cannot be unpacked, a screen says why.
- Puyo Pop no longer deletes its own cover picture from the list.
- All vibration is off by default. Settings: Tick (SOFT or STRONG) for the buttons, Vibration for games. The setting from 0.0.10 is not used, the one from 0.0.11 is kept.
- The cross on the screen works at once: touch an arm and you move, no drag needed. Turning back needs about half the finger travel. The middle is still OK. Checked on our 808 with simulated touches, not by hand yet.
- SonicN no longer stops for a tenth of a second about three times a second. Checked on a computer and on our 808.
- Sound: if the phone refuses the sound, GΔGE asks again. "Report a bug" now shows what happened to the sound and if the phone is in the Silent profile (then GΔGE is silent too).

This fix was tested on a computer with drive E: absent. **It is not confirmed on a phone without drive E: yet.**

## Known issues
- **Button layouts are not finished.** Many games (about half) get the full keypad instead of only the buttons they use, for example Tony Hawk
  (it really uses 2, 4, 5, 6, the d-pad and the soft keys). Please tell us which game needs which buttons.
- **Vibration is not confirmed to work.** The app sends it to the phone's motor, but nothing was felt on our test phone, not even in another app. We are looking into it. While the charger or USB cable is connected, the phone itself switches the motor off. Settings shows "BLOCKED BY PHONE (CHARGER?)".
- Tested on one phone and a handful of games only.
- Shadowkey was checked only up to the name entry screen.
- Some games have no sound, run slowly, show a black screen or close.
- Speed on the 808 in our runs: about 60 fps (Brick Attack, Tony Hawk), 35-46 (Red Faction), about 29 (Crash), 17-30 (Asphalt), 20-25 (Shadowkey).
- Sound works on our Nokia 808, checked by ear. The automated game runs were done with the sound off, so not every game was listened to.

## Games we ran
Brick Attack, Tony Hawk's Pro Skater, Asphalt Urban GT, Rayman 3, Red Faction, Crash Nitro Kart, The Elder Scrolls: Shadowkey.
Each was started, played by an automatic script for about a minute and closed without errors. That does not mean it can be finished.
The script ran on a test build of the same code.

Found a problem? Tell us the game, the phone and what you saw.

## Other files
`BrickAttack_6.7_N-Gage.zip`: the N-Gage package of the included game. Not confirmed on a real N-Gage yet.

## Source and licence
GNU GPL v3. Source of this build, licence texts and third-party parts: `gage-0.0.12-src.zip`.
Fonts: Jersey 10 and Silkscreen (SIL OFL 1.1). Pictures and sounds are not covered by the GPL.
NOKIA and N-GAGE are trademarks of their owners; this project is not affiliated with or endorsed by them.

## Credits
Code and data from others in this release:
- **puff** by Mark Adler (zlib licence, https://github.com/madler/zlib/tree/master/contrib/puff): parts of our unpacking code are adapted from it.
- **Liberation Sans** (SIL Open Font License 1.1, https://github.com/liberationfonts/liberation-fonts), converted to a bitmap table.
- **Series 60 SDK 1.2** by Nokia (2003): the function names and numbers old games ask for come from its import libraries.
  The SDK itself is not included.

Learned from, no code taken:
- **EKA2L1** (GPL-3.0, https://github.com/EKA2L1/EKA2L1), the Symbian and N-Gage emulator: we used its source to confirm how the
  system call interface of early Symbian works.

Related project:
- **ngage-emu** by Michael Fitzmayer (MIT, https://github.com/ngagesdk/ngage-emu): a separate emulator of the N-Gage hardware.
  No code or data from it is used here.

If we missed someone, please tell us and we will correct it.

## Brick Attack: photo credits
The same file is installed with the game (CREDITS.txt in its folder).
```
BRICK ATTACK - PHOTO CREDITS

The phone sprites in this game were made from the photographs below, found on Wikimedia Commons.
All of them were modified: cut out from the background, straightened, recoloured, scaled down to
game size and redrawn by hand in places. The rear views were drawn after the outlines of the same
photographs. Phone names and the logos visible on the photographs belong to their owners;
this free game is not affiliated with or endorsed by Nokia.

Sprites made from photos under CC BY-SA are licensed under the same CC BY-SA version as their photo.

Nokia 3310
  Photo: "Nokia 3310 blue.jpg" by Michael Brandtner
  https://commons.wikimedia.org/wiki/File:Nokia_3310_blue.jpg
  License: Public domain (released by the author)
  Modified.

Nokia 5110
  Photo: "Nokia 5110 NSE-1NX.jpg" by Mustaraamattu
  https://commons.wikimedia.org/wiki/File:Nokia_5110_NSE-1NX.jpg
  License: CC BY-SA 3.0, https://creativecommons.org/licenses/by-sa/3.0/
  Modified. The 5110 sprite is licensed under CC BY-SA 3.0.

Nokia 6310
  Photo: "Nokia6310i.JPG" by Cybula00
  https://commons.wikimedia.org/wiki/File:Nokia6310i.JPG
  License: Public domain (released by the author)
  Modified.

Nokia 7110
  Photo: "Nokia 7110 Open.jpg" by Jakez
  https://commons.wikimedia.org/wiki/File:Nokia_7110_Open.jpg
  License: CC BY-SA 3.0, https://creativecommons.org/licenses/by-sa/3.0/
  Modified. The 7110 sprite is licensed under CC BY-SA 3.0.

Nokia 8110
  Photo: "Nokia 8110.jpg" by Lewis Collard
  https://commons.wikimedia.org/wiki/File:Nokia_8110.jpg
  License: CC BY-SA 3.0, https://creativecommons.org/licenses/by-sa/3.0/
  Modified. The 8110 sprite is licensed under CC BY-SA 3.0.

Nokia 8800
  Photo: "Nokia8800 cybula00.jpg" by Cybula00
  https://commons.wikimedia.org/wiki/File:Nokia8800_cybula00.jpg
  License: Public domain (released by the author)
  Modified.

Nokia 3650
  Photo: "Nokia 3650 Front and Back.jpg" by Conrad Longmore
  https://commons.wikimedia.org/wiki/File:Nokia_3650_Front_and_Back.jpg
  License: CC0 1.0, https://creativecommons.org/publicdomain/zero/1.0/
  Modified (front and rear view).

Nokia 7650
  Photo: "Nokia 7650 02.jpg" by Miguel Duran (museo8bits), El Museo de los 8 Bits, http://www.museo8bits.com
  https://commons.wikimedia.org/wiki/File:Nokia_7650_02.jpg
  License: CC BY-SA 2.5, https://creativecommons.org/licenses/by-sa/2.5/
  Modified. The 7650 sprite is licensed under CC BY-SA 2.5.

N-Gage QD
  Photo: "Nokia-NGage-QD-Front-Flat.jpg" by Evan-Amos
  https://commons.wikimedia.org/wiki/File:Nokia-NGage-QD-Front-Flat.jpg
  License: Public domain (released by the author)
  Modified.

Everything else (enemies, bosses, planets, font, title cards) was drawn for this game.
```

## SHA-256
See `SHA256SUMS` in the release.
