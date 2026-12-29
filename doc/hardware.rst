..
   Copyright (c) 2026 Muhammad Waleed Badar
   SPDX-License-Identifier: GPL-3.0-only

Hardware
########

zspot DK
********

The board ``zspot_dk/esp32s3/procpu``, which this repository defines
(``boards/zspot/zspot_dk``):

- ESP32-S3 with 16 MB flash and 8 MB octal PSRAM
- 1.5" 466x466 round CO5300 AMOLED display with CST8XX touch controller,
  drawn in 24 bits a pixel. The
  panel is wired for four data lines; the board drives it over single-line
  SPI on the first of them
- The screens take the square inside the circle (``CONFIG_ZSPOT_UI_ROUND``),
  about 330 pixels wide
- Rotary knob, which sets the volume (alias ``zspot-knob``). Pressing it
  plays and pauses; held for three seconds it starts the Wi-Fi setup
- No audio DAC: the I2S output is on the TX1, TX2 and RX2 pins of the
  expansion connector, for an external I2S DAC

What the player adds to the board is in
``app/boards/zspot_dk_esp32s3_procpu.overlay``.

VIEWE UEDX32480035E-WB-A
************************

- ESP32-S3 with 16 MB flash and 8 MB octal PSRAM
- 3.5" 480x320 ST7796S display with CHSC6X touch controller, used in
  landscape
- Backlight enable on GPIO13, exposed to the player as ``zspot-backlight``
- No audio DAC: an external I2S DAC is required

The board's overlays are ``app/boards/uedx32480035e_wb_a_esp32s3_procpu.overlay``
(display and touch orientation, backlight) and
``app/socs/esp32s3_procpu.overlay`` (I2S pins).

MAX98357 amplifier
******************

The MAX98357 is a class-D amplifier with an I2S input that drives a speaker
directly. It connects to the two boards as follows; the pins of the zspot DK
are on its expansion connector.

.. list-table::
   :header-rows: 1
   :widths: 16 20 20 44

   * - MAX98357 pin
     - zspot DK
     - UEDX32480035E-WB-A
     - Notes
   * - DIN
     - TX1 (GPIO43)
     - GPIO5
     - Audio data
   * - BCLK
     - TX2 (GPIO39)
     - GPIO6
     - Bit clock
   * - LRC
     - RX2 (GPIO40)
     - GPIO7
     - Word select
   * - GND
     - GND
     - GND
     - Common ground with the board
   * - Vin
     - 5 V or 3.3 V
     - 5 V or 3.3 V
     - 2.5 to 5.5 V; 5 V gives the most output power
   * - OUT+ / OUT-
     - Speaker
     - Speaker
     - 4 to 8 Ω directly across the two; never connect either to ground
   * - GAIN
     - Unconnected
     - Unconnected
     - Default gain; tie to GND or Vin to change it
   * - SD
     - Unconnected
     - Unconnected
     - Mono mix of both channels on the usual breakouts; to Vin for the left
       channel only; low mutes

No master clock is used. The firmware sends 16-bit stereo at 44.1 kHz.

.. figure:: images/max98357-wiring-zspot-dk.svg
   :alt: The zspot DK wired to the MAX98357 and the speaker: RX2 to LRC, TX2
         to BCLK, TX1 to DIN, ground and power
   :width: 720
   :align: center

   The MAX98357 on the zspot DK.

.. figure:: images/max98357-wiring-uedx32480035e.svg
   :alt: The UEDX32480035E-WB-A wired to the MAX98357 and the speaker: GPIO7
         to LRC, GPIO6 to BCLK, GPIO5 to DIN, ground and power
   :width: 720
   :align: center

   The MAX98357 on the UEDX32480035E-WB-A.

.. note::

   ``SD`` in the pinctrl names means *serial data* and goes to the amplifier's
   ``DIN``. The amplifier's own ``SD`` pin is *shutdown* and must not be
   connected to the data pin.

Volume is applied in software by the I2S sink, so ``GAIN`` only sets the
maximum loudness.

Other boards
************

The player needs IPv4 networking, an I2S device behind the devicetree alias
``zspot-i2s``, a display with touch for the UI, and enough RAM; see
:doc:`getting_started`. The ``native_sim`` target shows the minimum set of
overlays and options for a new board.

A button behind the optional alias ``zspot-button`` enters the Wi-Fi setup
over the player's own access point when held for three seconds. The alias
names a ``zephyr,input-longpress`` node over the board's button, with
``long-delay-ms`` of 3000 and ``INPUT_KEY_WLAN`` as its long code; the
board's overlay does this with the BOOT button.

A codec that has to be set up over I2C or SPI (one with a Zephyr audio codec
driver) goes behind the optional alias ``zspot-codec``, with
``CONFIG_AUDIO_CODEC=y``. The sink configures it for the I2S format, with the
SoC driving the clocks, and mutes it while paused. Volume stays in software.
