..
   Copyright (c) 2026 Muhammad Waleed Badar
   SPDX-License-Identifier: GPL-3.0-only

The player
##########

The application in ``app/`` turns a board with a display and an I2S DAC into
a Spotify Connect speaker with its own touch UI.

ESP32-S3
********

The supported board is the VIEWE UEDX32480035E-WB-A (ESP32-S3, 8 MB PSRAM,
480x320 touch display). It has no DAC on board; see :doc:`hardware` for the
wiring.

.. code-block:: sh

   west build -p -b uedx32480035e_wb_a/esp32s3/procpu zspot/app
   west flash

Using it
********

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - Control
     - Action
   * - Wi-Fi symbol, held 1 second
     - Wi-Fi settings: pick a network and type the password. Stored networks
       are listed first; hold one for 1 second to forget it. The symbol is
       red while the network or the Spotify connection is down.
   * - Search bar
     - Search for songs, artists, albums and playlists and play a hit
   * - List button
     - Your Library: Liked Songs and playlists
   * - Microphone button
     - Switch between cover and lyrics
   * - Repeat button
     - Cycle through off, repeat the queue and repeat the track (shown with
       a "1"). The Spotify app shows either repeat as on, and its repeat
       toggle turns the button on and off. Skipping ahead ends repeating the
       track, as in the app.

Wi-Fi credentials are stored on the device. Once it is connected, select it
in the Spotify app; the layout adapts to the resolution and orientation of
the display.

Wi-Fi setup from a phone
========================

The network can also be entered from a phone, which is the way for a player
without a screen (``CONFIG_ZSPOT_PROVISIONING``, on where the board has the
button alias ``zspot-button``, see :doc:`hardware`):

1. Hold the button for three seconds. The player becomes an open access point
   named ``zspot-`` and the last four digits of its MAC address, and a notice
   on the screen, where there is one, says so.
2. Join that network with the phone and open ``192.168.4.1``. The browser is
   sent on to ``https://192.168.4.1`` and warns about the certificate, which
   is the player's own: go on.
3. The page lists the networks around the player, with the stored ones
   marked. Pick one or type its name, type the password, and join.

.. figure:: images/wifi-setup.png
   :alt: The Wi-Fi setup page on a phone: the networks around the player, a
         password field and the Join button
   :width: 320
   :align: center

   The Wi-Fi setup page, with demo data.

The player stores the network, leaves its own and connects. Without a network
entered, the access point goes after ten minutes
(``CONFIG_ZSPOT_PROVISIONING_TIMEOUT_SECONDS``).
``CONFIG_ZSPOT_PROVISIONING_PASSWORD`` gives the access point a WPA2 password
instead of leaving it open.

The device remembers the account that picked it and signs in on its own after
a restart, so it only has to be picked once
(``CONFIG_ZSPOT_CREDENTIALS_STORED``). When Spotify no longer accepts the
stored credentials, they are removed and the device waits to be picked again.

The Spotify credentials are stored encrypted: they go through Zephyr's secure
storage, which seals them with AES-GCM under a key derived from the ID of the
device before they reach the settings. A copy of the flash does not show
them, and an entry that was altered is refused. This is not protection from
somebody who has the device in hand, since the device ID can be read from it
as well; that takes the flash encryption of the SoC, which burns eFuses and
is left for when the firmware is no longer in development.

The Web API credentials (client ID, client secret and refresh token) are kept
the same way, once a build has carried them to the device; see
:ref:`search-and-your-library`. So are the Wi-Fi passwords, which Zephyr's
Wi-Fi credentials library keeps in the secure storage.

Another account takes the device over by picking it in its Spotify app, on
the same network: the device signs out, signs in with that account and
remembers it instead. Should Spotify reject the new account, the device goes
back to the one before.

When the last track of the queue has been played, the device reports the end
to Spotify and shows that track paused at its start.

After a restart the Now Playing screen shows the last song, paused where it
was paused, instead of the notice to pick the device. The song is kept
wherever the settings subsystem is enabled; there is no option for it. Play
starts it on this device and goes on with
its playlist or album when it was played from one; the progress slider picks
where it starts. This uses the Web API set up for
:ref:`search and Your Library <search-and-your-library>`; without that the
notice is shown as before.

Writing to the flash interrupts the audio, so the song is stored while none
goes out: when it is paused or moved, when it was just started, at the end
of the queue and when another device takes over. A song that the queue moved
on to without a break is stored at the next such moment. When the power is
cut in the middle of a queue, the device therefore comes back with the song
stored last, usually the one the queue was started with.

A swipe to the left over the cover goes to the next song, a swipe to the
right to the one before, like the two buttons. Swipes anywhere else on the
screen do nothing.

The screen turns off after ``CONFIG_ZSPOT_SCREEN_TIMEOUT_SECONDS`` (60 by
default, 0 to keep it on) without a touch, together with the backlight when
the board has the devicetree alias ``zspot-backlight``. The next touch wakes
it and does nothing else; playback is not affected.

Lyrics come from `LRCLIB <https://lrclib.net>`_ and need no account. Lists
show the first 30 entries, and the fonts cover Latin text only.

A battery symbol appears next to the Wi-Fi symbol when the board has a fuel
gauge behind the devicetree alias ``fuel-gauge0``.

.. _search-and-your-library:

Search and Your Library
***********************

These use the Spotify Web API and need a one-time setup:

#. Create an application at https://developer.spotify.com/dashboard with the
   Web API enabled and the redirect URI ``http://127.0.0.1:8888/callback``.
#. Export its credentials as ``ZSPOT_WEB_CLIENT_ID`` and
   ``ZSPOT_WEB_CLIENT_SECRET``, e.g. from a private file that ``~/.bashrc``
   sources.
#. Run ``scripts/spotify_authorize.py --save <that file>`` and approve the
   access in the browser; it adds ``ZSPOT_WEB_REFRESH_TOKEN``.
#. Build once with ``-DCONFIG_ZSPOT_WEB_CREDENTIALS_BUILT_IN=y`` from a shell
   that has the three variables, and flash that. It carries the credentials
   to the device, which stores them encrypted at its first start.
#. Build again without that option and flash that. The device uses the stored
   credentials, and its firmware no longer holds them.

.. code-block:: sh

   west build -p -b <board> zspot/app -- -DCONFIG_ZSPOT_WEB_CREDENTIALS_BUILT_IN=y
   west flash
   west build -p -b <board> zspot/app
   west flash

A build without the option leaves the variables alone, whatever the shell has
set. To change the credentials of a device, carry the new ones to it the same
way. A player without settings storage, as the simulator is configured, has
nowhere to keep them and needs the option at every build.

.. warning::

   The values give access to the account: keep them out of version control.
   A build made with ``CONFIG_ZSPOT_WEB_CREDENTIALS_BUILT_IN`` holds them as
   plain text: do not share its firmware file or its build directory.

Search lists songs, artists, albums and playlists, in that order. A song is
played followed by the songs listed after it; an artist, album or playlist is
played as a whole. Podcasts and episodes are not searched.

native_sim
**********

The display is an SDL window with the mouse as the touch screen. The audio
goes through Zephyr's native_sim I2S driver to the host's default ALSA device
(``CONFIG_I2S_NATIVE_SIM_ALSA``). It needs the SDL2 and ALSA development
packages (``SDL2-devel`` and ``alsa-lib-devel`` on Fedora, ``libsdl2-dev`` and
``libasound2-dev`` on Debian and Ubuntu). Another ALSA device or a file is
picked with ``--i2s_tx_tx=<path>``, e.g. ``--i2s_tx_tx=alsa:hw:0,0`` or
``--i2s_tx_tx=out.pcm`` for raw 16-bit little-endian stereo PCM at 44.1 kHz.

The simulator reaches the network through a TAP interface, ``zeth``, with
internet access through NAT on the host. Build, then run with the ``run_tap``
target, which creates the interface before the player starts and removes it
once the player has ended, also by Ctrl+C or when it is killed:

.. code-block:: sh

   west build -p -b native_sim/native/64 zspot/app
   west build -t run_tap

``sudo`` asks for the password. The net-tools are taken from
``tools/net-tools`` next to the Zephyr tree, or from ``ZEPHYR_NET_TOOLS``.

The settings, with the account and the Wi-Fi networks, are in ``flash.bin``
in the build directory, the flash simulator's file; ``--flash_erase`` on the
command line of the player starts over.

The Wi-Fi is two simulated radios without a supplicant: the simulator cannot
join a network and reaches the internet over ``zeth``, but the Wi-Fi setup
over the access point runs. The button is the left Control key, held for
three seconds in the display window. ``run_tap`` routes the network of the
setup into the simulator, so the page is at ``192.168.4.1`` in the host's
browser as it is on a phone. The simulated radios see no networks; type the
name of one. A build with ``-DCONFIG_LOG=y`` logs the steps and the network
stored.

The Spotify app finds devices through mDNS on its own network. To make the
simulator visible there:

.. code-block:: sh

   scripts/native_sim_lan_bridge.py 8080 192.0.2.1 &
   avahi-publish-service zspot _spotify-connect._tcp 8080 \
       VERSION=1.0 CPath=/spotify_info Stack=SP &

Checking the audio without a DAC
********************************

Build with ``-DCONFIG_ZSPOT_PCM_TAP=y`` and the player serves a copy of its
audio on TCP port 5000:

.. code-block:: sh

   nc zspot.local 5000 | aplay -f S16_LE -r 44100 -c 2 -B 1000000 -R 1000000

When the copy sounds right but the DAC does not, the fault is in the I2S
configuration, the wiring or the DAC.

Without the screen
******************

``CONFIG_ZSPOT_UI=n`` builds the player for a device without a display. Only
what draws on the screen or feeds it goes with that option: the Now Playing
screen, the covers, Your Library, the search, the lyrics, the battery
indicator and the Wi-Fi settings. The rest is the same player: Spotify
Connect, the stored credentials, the last song, the Web API and the
watchdog, which then watches the system workqueue alone.

The last song is kept as with the screen. ``track_pause(false)`` starts it
(``app/src/track.h``), which is what the Play button calls; a device with
keys of its own calls it from their handler. ``webapi_play()`` starts any
track on the device, and ``webapi_submit()`` runs other Web API requests
(``app/src/webapi.h``).

Application options
*******************

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Kconfig
     - Purpose
   * - ``ZSPOT_AUDIO_QUALITY_96``, ``ZSPOT_AUDIO_QUALITY_160``,
       ``ZSPOT_AUDIO_QUALITY_320``
     - Bit rate of the stream that is asked for (320 kbit/s by default)
   * - ``ZSPOT_BATTERY_POLL_SECONDS``
     - Interval between two fuel gauge readings
   * - ``ZSPOT_CREDENTIALS_JSON``
     - Credentials given to the build; skips the zeroconf hand-over and
       takes precedence over stored ones
   * - ``ZSPOT_CREDENTIALS_STORED``
     - Keep the Spotify and the Web API credentials on the device, encrypted
       (on by default where the settings subsystem is enabled)
   * - ``ZSPOT_KNOB``
     - The rotary encoder of the board sets the volume, and its press
       plays and pauses
   * - ``ZSPOT_PCM_TAP`` / ``ZSPOT_PCM_TAP_PORT``
     - Copy of the audio over TCP
   * - ``ZSPOT_PROVISIONING``, ``ZSPOT_PROVISIONING_PASSWORD``,
       ``ZSPOT_PROVISIONING_TIMEOUT_SECONDS``
     - Wi-Fi setup over an access point of the player, entered by holding
       the button for three seconds (on where the board has the alias)
   * - ``ZSPOT_SCREEN_TIMEOUT_SECONDS``
     - Idle time before the screen turns off (0: never)
   * - ``ZSPOT_UI_ROUND``
     - The display is round: the screens are laid out in the square that
       fits into its circle
   * - ``ZSPOT_WATCHDOG_TIMEOUT_SECONDS``
     - How long the system workqueue or the UI thread may stop for before
       the player restarts (60 s)
   * - ``ZSPOT_WEB_CREDENTIALS_BUILT_IN``
     - Build the Web API credentials of the environment into the firmware,
       to carry them to a device once; off by default

The full list is in ``app/Kconfig``.
