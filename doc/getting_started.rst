..
   Copyright (c) 2026 Muhammad Waleed Badar
   SPDX-License-Identifier: GPL-3.0-only

Getting started
###############

Requirements
************

- Zephyr 4.5 and a Zephyr SDK with a full libstdc++ (C++20), set up as in
  Zephyr's `Getting Started Guide
  <https://docs.zephyrproject.org/latest/develop/getting_started/index.html>`_.
- The host packages on top of Zephyr's own: ``openssl`` at build time, for
  the certificate of the Wi-Fi setup page (``CONFIG_ZSPOT_PROVISIONING``),
  and the SDL2 and ALSA development packages for the display and the sound
  of ``native_sim``:

  .. code-block:: sh

     sudo apt install openssl libsdl2-dev libasound2-dev   # Debian, Ubuntu
     sudo dnf install openssl SDL2-devel alsa-lib-devel    # Fedora

- The Python packages of Zephyr and of zspot, installed once the workspace
  is there (:ref:`setting-up-a-workspace`). Those of zspot bring the protocol
  buffers compiler; a ``protoc`` on the ``PATH`` does as well.
- MCUboot, which the manifest brings, for an image that only a bootloader
  checking its signature starts (:doc:`security`).
- A board with IPv4 networking and about 300 KB of heap for the protocol.
  With PSRAM (``CONFIG_ZSPOT_EXTERNAL_HEAP``) most of it comes from external
  memory.

.. _setting-up-a-workspace:

Setting up a workspace
**********************

The repository is a west manifest repository and a Zephyr module. Either
create a workspace from it:

.. code-block:: sh

   west init -m https://github.com/walidbadar/zspot --mr main zspot-workspace
   cd zspot-workspace && west update

or link it into an existing workspace:

.. code-block:: sh

   cd ~/zephyrproject
   ln -s /path/to/zspot zspot
   west config manifest.path zspot
   west update zephyr

Then, in the workspace, install the Python packages into the Python that
runs west, and fetch the binary blobs that a build for the ESP32-S3 takes:

.. code-block:: sh

   pip install -r zephyr/scripts/requirements-base.txt -r zspot/scripts/requirements.txt
   west blobs fetch hal_espressif

:doc:`player` goes on from here, with the builds for the boards and for
``native_sim``.

To use only the library from another project, add the repository to that
project's west manifest or pass ``-DZEPHYR_EXTRA_MODULES=/path/to/zspot``.

Building the documentation
**************************

.. code-block:: sh

   pip install -r doc/requirements.txt
   sphinx-build -b html doc doc/_build/html

Then open ``doc/_build/html/index.html``.
