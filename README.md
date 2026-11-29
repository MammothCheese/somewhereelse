# Somewhere Else

**A playable concept album for the M-VAVE FM-1.** A road trip in eight tracks: you drive, the radio plays music that
is composed live as you go, and you can play your own melodies over it on the keys. Every road is a place: 28 of them,
from the edge of town to the northern lights, and the journey grows stranger the further you go. Three times on the
way, the road stops for a story. At the end, the trip becomes an album cover for your shelf.

Built on [Dinghy](https://github.com/zvenson/dinghy) (zvenson), the minimal template of the
[Felucca](https://github.com/hugelton/Felucca) platform family: updates, USB rescue, MIDI, USB audio, flash storage and
the SMK-37 build come from there.

```
firmware/src/somewhere.c   <- the game: the roads, the car, the journey, the stories, the album
firmware/src/se/           <- the sound engine, the radio's composer, the story kit
firmware/gen/              <- the pictures, roads, fonts and story, generated
firmware/src/platform.c    <- Dinghy's platform (boot, USB, MIDI, updates, audio ISR, storage)
```

## The journey

- **Eight tracks:** Departure, Freedom, Wonder, Excess, Dislocation, Longing, Stillness, Somewhere Else. A record
  sleeve before each; the record turns over half way.
- **The road divides** after each track: choose between two places. The forks lead mostly to the places you'd expect
  next, and more often to unexpected ones later in the journey.
- **Stories** after tracks 2, 5 and 8: a title card, a close-up, a Polaroid, and a choice. Every other place has a
  few words of its own.
- **Keepsakes:** one from every place, kept for good on the trinket page.
- **The album:** the last track drives on into white; then the journey's own cover, which you can adjust and save to
  your shelf.
- **Free drive:** any road, any station, no end.

## The radio

Ten stations, each a style composed fresh every song: AFTERGLOW (synthwave), VELOUR (French house), UNDERPASS (trap),
PORCH LIGHT (americana), TIDELINE (surf rock), RIVIERA (italo disco), FAR FIELD (ambient), DAYDREAM (lo-fi),
OBSERVATORY (Berlin school), PARALLAX (minimalism). A journey starts with five; the rest are found on the road. Each
station paints the roads its own way.

## Playing

| FM-1 control | On the road |
| --- | --- |
| SELECT | The station |
| KNOB1 or PRESETS | Throttle: your speed (the song's tempo follows it) |
| KNOB2 / KNOB3 / KNOB4 | Filter / echo / drive |
| Keys | Play over the song |
| FX | Take the melody out, to play it yourself |
| REC | Loop four bars of what you play (REC again turns it off) |
| SEQ / ENV / LFO / ARP / GLO | Mute the drums / bass / pads / rhythm / lead |
| SAVE | The keepsakes you've found |
| EDIT | Options |
| HOME | The menu |
| PLAY | Choose (title, forks, stories, menus) |

On the title, SELECT chooses STORY, DRIVE or SHELF and PLAY starts. At a fork, turn a knob or press OCT to choose a
road and PLAY to take it. On the album cover, KNOB1 to KNOB4 set its colour, light, age and sleeve; PLAY saves it.

## Installing

Download `somewhere-X.Y.fwsc` from the Releases and install it as any Felucca-family firmware (the Firmware Hub, or
`python3 tools/fm1_install.py somewhere-X.Y.fwsc` over USB-MIDI). **Package identity: `FM-1_957`.**

## Building

As Dinghy: Linux x86-64 with the JieLi toolchain (`tools/get_toolchain.sh`) and the JieLi AC79 SDK, and Python 3 with
Pillow.

```sh
./build.sh                    # -> build/somewhere.fwsc
./build.sh --release 1.0      # -> build/somewhere-1.0.fwsc
sh tests/run_tests.sh         # the platform tests
CC=gcc tests/run_host.sh      # the game on your computer: build/host/somewhere.wav and screens
```

On Windows with WSL (Ubuntu holding the toolchain in `~/.jieli/toolchain` and the SDK in `~/sdk`):

```powershell
wsl -d Ubuntu -- sh wsl_build.sh
```

Or push a tag `vX.Y`: `.github/workflows/release.yml` builds the FM-1 and SMK-37 packages, runs the tests and
publishes the release.

## Licence

GPL-3.0-only, as Dinghy and Felucca: see `LICENSING.md`. "M-VAVE" and "FM-1" belong to their owners.
