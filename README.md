# Wii Visualizer

A Wii homebrew app that makes the console a Bluetooth speaker and draws visuals
that react to your music. Operated with GameCube controllers.

**Status:** it builds, and its audio analysis and media controls pass PC tests.
It has not been run on a real Wii yet.

## Build

On Windows, run `build.bat`. It pulls the latest version from this repo, builds,
and puts the SD card files in `dist\apps\wiivisualizer`. Copy the `apps` folder
to the root of the SD card and start **Wii Visualizer** from the Homebrew
Channel.

It needs [devkitPro](https://github.com/devkitPro/installer/releases/latest) with
"Wii Development", and Git for Windows for the update. `build.bat noupdate` skips
the update, `build.bat clean` deletes build output.

Album art also needs the JPEG library, from the devkitPro shell:
`pacman -S ppc-libjpeg-turbo`

The picture shows in the player panel and on the Tape Deck when the phone offers
it over Bluetooth. If you paired before this was added, forget the Wii on the
phone, choose "Forget paired phones" on the Wii, and pair again.

## Use

Pair your phone with **Wii Audio** and press play.

| GameCube input | Action |
|---|---|
| A | play / pause |
| L / R | previous / next song |
| D-pad left / right | change visualizer |
| D-pad up / down | volume |
| Control stick | rotate / tilt the view |
| C-stick up / down | zoom |
| B | lock / unlock the camera where it is |
| X | color theme |
| Y | effect burst |
| Z | show / hide the player panel |
| Start | settings: Bluetooth name and PIN, theme, demo signal, exit |

Any of the four ports works. Wii Remotes can't be used, because the Bluetooth
chip is busy receiving audio.

Visualizers: Oscilloscope, Spectrum Bars, Radial Burst, Liquid Orb, Terrain,
Tunnel, Particle Storm, Ribbons, Starfield Warp, Tape Deck, Album Art, Album Spin.
The cover can also go behind any visualizer, on the orb, tunnel and terrain, and
inside the Radial Burst ring; each is a switch in the Start menu.

Also in the Start menu:
- **Sound**: bass and treble (-9 to +9 dB) and a loudness option that lifts both when the volume is low.
- **Sensitivity**: how strongly the visualizers react (overall, bass, mid, treble), how easily beats are
  detected, and how fast the bars move. 100% is the default.
- **Album Colors** palette: takes its colors from the current cover and fades to the next one.
- **Track card**: a small card with the cover and song slides in when the song changes (Album art menu). **Demo signal** in the settings menu animates
them without a phone (silently).

## Things to check on the first run

1. The phone sees "Wii Audio", pairs, and sound comes out without dropouts.
2. Left and right are not swapped.
3. Song title and artist appear and change with the track.
4. A, L and R control the phone.
5. Each visualizer runs smoothly.

Settings and pairings are saved in `sd:/apps/wiivisualizer/`. If something goes
wrong with Bluetooth, `log.txt` in the same folder shows what happened on the
last run.

## Code

| Part | Files |
|---|---|
| Bluetooth stack (HCI, L2CAP, SDP, AVDTP, AVRCP) | `source/bt/bt.c` |
| USB transport and Bluetooth thread | `source/bt_wii.c` |
| Speaker output | `source/audio.c` |
| FFT, bands, beat detection | `source/analysis.c` |
| Visualizers | `source/vis_*.c`, listed in `source/visuals.c` |
| Player panel and settings menu | `source/ui.c` |

PC tests: `make -C tests` (needs gcc, for example under WSL).

The Bluetooth stack comes from the Bluetooth audio proof of concept for
Nintendont. The SBC decoder is Google's libsbc, Apache-2.0
(`source/bt/LICENSE.libsbc`).
