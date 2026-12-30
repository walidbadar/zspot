# zspot

<p align="center">
  <img src="doc/images/zspot-banner.svg" alt="zspot: Spotify Connect player based on the Zephyr RTOS" width="720">
</p>

A Spotify Connect player based on the
[Zephyr RTOS](https://zephyrproject.org), with the Spotify protocol packaged
as a Zephyr module.

<p align="center">
  <img src="doc/images/zspot-ui.png" alt="The player on native_sim: Now Playing, lyrics, a playlist from Your Library and the Wi-Fi password entry" width="840">
</p>
<p align="center"><em>Now Playing, lyrics, a playlist from Your Library and the Wi-Fi password entry, on native_sim with demo data.</em></p>

- Shows up as a device in the Spotify app and plays through an I2S DAC.
- Now Playing screen with cover art, progress, seeking, transport, repeat
  and volume controls.
- Search, Your Library (Liked Songs and playlists) and synced lyrics on the
  device.
- Wi-Fi setup on the screen, or from a phone over the player's own access
  point, for a player without a screen.
- Runs on the ESP32-S3 (the zspot DK and the VIEWE UEDX32480035E-WB-A) and on
  `native_sim`.
- The protocol library (`lib/zspot`) has a plain C API and can be used
  without the player.

A Spotify Premium account is required.

## Quick start

The shortest way to a player is the simulator, on a Linux host that has the
[Zephyr tools](https://docs.zephyrproject.org/latest/develop/getting_started/index.html)
and the SDL2 and ALSA development packages:

```sh
west init -m https://github.com/walidbadar/zspot --mr main zspot-workspace
cd zspot-workspace && west update
pip install -r zephyr/scripts/requirements-base.txt -r zspot/scripts/requirements.txt
west build -b native_sim/native/64 zspot/app
west build -t run
```

Then pick "ZSpot" in the Spotify app on the same network.
[Getting started](https://walidbadar.github.io/zspot/getting_started.html) has the requirements in
full, and [The player](https://walidbadar.github.io/zspot/player.html) the builds for the boards.

## Documentation

The full documentation is at <https://walidbadar.github.io/zspot/>.

- [Getting started](https://walidbadar.github.io/zspot/getting_started.html): requirements and
  [setting up a workspace](https://walidbadar.github.io/zspot/getting_started.html#setting-up-a-workspace).
- [The player](https://walidbadar.github.io/zspot/player.html): building for the
  [ESP32-S3](https://walidbadar.github.io/zspot/player.html#esp32-s3) and
  [`native_sim`](https://walidbadar.github.io/zspot/player.html#native-sim), the controls, and the setup of
  [Search and Your Library](https://walidbadar.github.io/zspot/player.html#search-and-your-library).
- [Hardware](https://walidbadar.github.io/zspot/hardware.html): the boards and the
  [MAX98357 amplifier](https://walidbadar.github.io/zspot/hardware.html#max98357-amplifier).
- [The library](https://walidbadar.github.io/zspot/library.html): a
  [minimal example](https://walidbadar.github.io/zspot/library.html#minimal-example), the API, events and
  configuration.
- [Architecture](https://walidbadar.github.io/zspot/architecture.html),
  [Security](https://walidbadar.github.io/zspot/security.html) and
  [Troubleshooting](https://walidbadar.github.io/zspot/troubleshooting.html).

## Licence

GPL-3.0, like [cspot](https://github.com/feelfreelinux/cspot), from which the
protocol core is derived. See the [licence page](https://walidbadar.github.io/zspot/licence.html) for the
bundled code and trademarks.
