# Somewhere Else

**A musical road trip for the M-VAVE FM-1.** Drive through an ever-changing landscape while a generative soundtrack
unfolds around you, and play along whenever inspiration strikes. Play through the story, drive without a destination
or compose with the generative groovebox.

### [Read the visitor guide →](https://mammothcheese.github.io/somewhereelse/guide.html)

The guide is the best place to start: what the game is, the main menu, and every control.

- **[Play it in your browser](https://mammothcheese.github.io/somewhereelse/play.html)**: the real firmware, running
  on a pretend FM-1.
- **[Install with the Firmware Hub](https://thefirmwarehub.com/firmware/somewhereelse)**, or download the latest
  `.fwsc` from the **[releases](https://github.com/MammothCheese/somewhereelse/releases/latest)**.

## At a glance

- **Story:** a road trip in eight tracks. The road divides after each one; three times on the way it stops for a
  story with a choice. Collect a keepsake from every place and finish with an album cover made from where you went.
- **Free drive:** any of 28 places, any station, as long as you like.
- **The radio:** ten stations, each a style composed fresh as you drive: AFTERGLOW (synthwave), VELOUR (French
  house), UNDERPASS (trap), PORCH LIGHT (americana), TIDELINE (surf rock), RIVIERA (italo disco), FAR FIELD
  (ambient), DAYDREAM (lo-fi), OBSERVATORY (Berlin school), PARALLAX (minimalism).
- **Play along:** the keys play over the song, in key. Mute the generated parts and take the lead; loop four bars.
- **The groovebox (GROOVE):** a four-track tape of melody, bass, chords and drums, each from any station. Generate
  parts, write and record your own loops A to D, shape the sound with effects, then take the tape out on the road.
- **MIDI:** a MIDI keyboard on the TRS jack or USB plays and records exactly as the FM-1's keys do.

## The controls, in one rule

**SELECT is where, ALGORITHM is what plays.** SELECT moves through menus, forks and tracks, and changes the road in
free drive. ALGORITHM changes the station, or a track's instrument in the groovebox. The rest are in the
[guide](https://mammothcheese.github.io/somewhereelse/guide.html).

| FM-1 control | On the road |
| --- | --- |
| ALGORITHM | The station |
| SELECT | The road (free drive) |
| PRESETS or KNOB1 | Your speed: the song's tempo follows it |
| KNOB2 / KNOB3 / KNOB4 | Filter / echo / drive |
| Keys | Play over the song |
| FX | Take the melody out, to play it yourself |
| REC | Loop four bars of what you play |
| SEQ / ENV / LFO / ARP / GLO | Mute the drums / bass / pads / rhythm / lead |
| PLAY | Pause; choose at the title and in the stories |
| HOME | The menu |

## Installing

Install from the [Firmware Hub](https://thefirmwarehub.com/firmware/somewhereelse), or download the latest
`somewhere-X.Y.fwsc` from the [releases](https://github.com/MammothCheese/somewhereelse/releases/latest) and install it
as any Felucca-family firmware (`python3 tools/fm1_install.py somewhere-X.Y.fwsc` over USB-MIDI).
**Package identity: `FM-1_2020`.**

## Building

Built on [Dinghy](https://github.com/zvenson/dinghy) (zvenson), the minimal template of the
[Felucca](https://github.com/hugelton/Felucca) platform family: updates, USB rescue, MIDI, USB audio and flash storage
come from there.

```
firmware/src/somewhere.c   <- the game: the roads, the car, the journey, the stories, the album
firmware/src/fourtrack.c   <- the groovebox
firmware/src/se/           <- the sound engine, the radio's composer, the story kit
firmware/gen/              <- the pictures, roads, fonts and story, generated
firmware/src/platform.c    <- Dinghy's platform (boot, USB, MIDI, updates, audio, storage)
emu/                       <- the browser version (WebAssembly)
docs/                      <- the guide and the play page
```

As Dinghy: Linux x86-64 with the JieLi toolchain (`tools/get_toolchain.sh`) and the JieLi AC79 SDK, and Python 3 with
Pillow.

```sh
./build.sh                    # -> build/somewhere.fwsc
./build.sh --release X.Y      # -> build/somewhere-X.Y.fwsc
sh tests/run_tests.sh         # the platform tests
CC=gcc tests/run_host.sh      # the game on your computer: build/host/somewhere.wav and screens
```

On Windows with WSL (Ubuntu holding the toolchain in `~/.jieli/toolchain` and the SDK in `~/sdk`):

```powershell
wsl -d Ubuntu -- sh wsl_build.sh
```

Or push a tag `vX.Y`: `.github/workflows/release.yml` builds the FM-1 package, runs the tests and publishes the
release.

## License

GPL-3.0-only, as Dinghy and Felucca: see `LICENSING.md`. "M-VAVE" and "FM-1" belong to their owners; this game is not
made or endorsed by them.
