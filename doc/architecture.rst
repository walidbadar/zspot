..
   Copyright (c) 2026 Muhammad Waleed Badar
   SPDX-License-Identifier: GPL-3.0-only

Architecture
############

Layers
******

.. code-block:: none

   +--------------------------------------------------------------+
   |  app/        LVGL UI, Wi-Fi, library view, lyrics, battery   |
   +--------------------------------------------------------------+
   |  include/zspot/zspot.h               plain C API             |
   +--------------------------------------------------------------+
   |  lib/zspot/src/core   Spotify protocol (derived from cspot)  |
   |  lib/zspot/src/port   threads, sync, sockets, TLS, crypto,   |
   |                       mDNS, zeroconf, JSON, protobuf         |
   |  lib/zspot/src/audio  I2S sink    third_party/tremor  Vorbis |
   +--------------------------------------------------------------+
   |  Zephyr: kernel, networking, Mbed TLS / PSA, nanopb, LVGL,   |
   |          I2S, display and input drivers                      |
   +--------------------------------------------------------------+

The protocol core is C++20. Zephyr's SDK ships libstdc++ without thread
support, so ``std::mutex``, ``std::condition_variable`` and ``std::thread``
are replaced by small classes on Zephyr kernel objects in
``lib/zspot/src/port`` (``sync.h``, ``thread.h``, ``queue.h``).

Threads
*******

.. list-table::
   :header-rows: 1
   :widths: 25 75

   * - Thread
     - Role
   * - ``zspot_main``
     - Connects and authenticates, then dispatches Mercury packets
   * - ``zspot_mercury``
     - Receives packets from the Spotify access point, answers pings and
       reconnects when the connection is lost
   * - ``zspot_queue``
     - Loads track metadata, audio keys and CDN URLs ahead of playback
   * - ``zspot_player``
     - Streams and decodes the audio and hands PCM to the application
   * - ``zspot_zeroconf``
     - Serves the credential hand-over endpoint
   * - LVGL work queue
     - Draws the UI and runs the touch handlers of the player

Watchdog
********

Zephyr's task watchdog (``CONFIG_ZSPOT_WATCHDOG``, ``app/src/watchdog.c``)
restarts the device, with a line in the log that names the thread, when one
of these has not fed it for ``CONFIG_ZSPOT_WATCHDOG_TIMEOUT_SECONDS`` (60 s):

- the system workqueue, where the network comes up and the clock is checked
- the LVGL work queue, on a device with a screen: its touch handlers call
  into the library and hold its locks

The protocol threads are not watched: the Mercury thread times its own pings
and reconnects, and the others wait on it or on the network with timeouts.

Where the board has a hardware watchdog (devicetree alias ``watchdog0``),
the task watchdog feeds it every second. It resets a kernel that has
stopped, a fatal error included, within about 2 s.

Connection handling
*******************

- The session drops the connection when a network interface goes down, or at
  the latest when Spotify's ping has been missing for about two minutes.
- Reconnection retries with a backoff from 1 to 30 seconds. An interface or
  an IPv4 address that appears starts the next attempt at once.
- Requests issued while the connection is down fail on the dispatch thread
  instead of using a connection that is being replaced.
- A track whose metadata or audio key request was cut off is loaded again
  once the connection is back, instead of being skipped.
- The application receives ``ZSPOT_EVENT_CONNECTION_LOST`` and
  ``ZSPOT_EVENT_CONNECTION_RESTORED``; the player turns its network symbol red
  in between.

Server verification
*******************

The player verifies the servers it talks to over TLS against five root
certificates that it carries (``app/certs``): those of the access point
look-up, the login, the Web API and its tokens, the covers and the lyrics.
The library is told which with ``CONFIG_ZSPOT_TLS_SEC_TAG``; without it,
nothing is verified.

- The audio CDNs are verified as well (``CONFIG_ZSPOT_TLS_VERIFY_CDN``).
  Spotify names a CDN per track, and they do not share an authority: a
  track on a CDN whose root is not among the five cannot be played, and
  the player logs the failed handshake. The audio itself is encrypted with
  a key that arrives over the session, so the verification protects the
  parsers of the response and of the Ogg stream, not the content.
- A response body is collected up to the size the request expects: a piece
  of a track, or ``CONFIG_ZSPOT_HTTP_BODY_MAX_SIZE`` for the JSON of the
  look-ups. A server that sends more, or announces more, ends the request
  before the memory is spent on it.
- The session with the access point is not TLS. It is encrypted with keys
  from a Diffie-Hellman exchange, of which the access point signs its half
  with a key of Spotify. The library gives the session up when that
  signature is missing or wrong (``CONFIG_ZSPOT_AP_VERIFY``) or a packet
  arrives with a wrong MAC, and checks the sizes inside a packet against
  its length before reading anything by them.
- The validity period of a certificate is checked against the clock of the
  device, which ``app/src/clock.c`` sets from an NTP server
  (``CONFIG_ZSPOT_CLOCK_SERVER``) once the network is up and checks once a
  day. Until the server has answered, the clock runs from the time of the
  build. NTP is not authenticated, so an answer is refused when it lies
  before the time of the build, or when it would move a clock that was
  already set by more than an hour, unless the server insists for three
  checks in a row.

TLS sessions
************

Every track means new connections to the same few servers. The HTTP client
asks each server to resume the session of the connection before, which
spares the key exchange and the verification of a signature. Spotify's
servers resume a session by its ticket, so Mbed TLS is built with session
tickets for TLS 1.2 (``app/mbedtls/zspot_mbedtls_config.h``), and Zephyr
keeps six sessions (``CONFIG_NET_SOCKETS_TLS_MAX_CLIENT_SESSION_COUNT``).

Random numbers
**************

Every random number of the cryptography is read from the hardware generator
of the SoC when it is needed (``CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG``):
PSA keeps no seeded generator, and there is no fallback to a
non-cryptographic one. TLS and the secure storage draw their first numbers
once the Wi-Fi radio runs, the condition under which the generator of the
ESP32 is rated.

Memory
******

On the ESP32-S3 the large buffers live in PSRAM: the Mbed TLS heap, the
protocol thread stacks, the decoder buffers and the LVGL memory pool, which
also holds the cover art and the Web API responses of the library view. The
stack of the player's Web API thread comes from the heap of the library
(``zspot_mem_alloc()``), so that it does not take LVGL to have it. The
display's render buffer stays in internal RAM because the SPI DMA cannot read
from PSRAM.

Discovery and hand-over
***********************

#. The device advertises ``_spotify-connect._tcp`` with mDNS and answers the
   Spotify app's ``getInfo`` request on ``/spotify_info``.
#. When a user picks the device, the app posts encrypted credentials to the
   same endpoint (``addUser``).
#. The library logs in with them and keeps Spotify's reusable credentials,
   which the application can store to skip the hand-over on the next boot.
   The player does so in the settings (``app/src/credentials.c``).
#. The endpoint stays up. When the Spotify app of another account picks the
   device, the player ends the session and starts one with the credentials
   handed over. The library keeps those apart from the ones the running
   session signed in with, which it also reconnects with.
