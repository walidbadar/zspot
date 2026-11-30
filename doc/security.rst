Secure boot
###########

What the player stores on its flash is encrypted by the secure storage with a
key derived from the ID of the device (:doc:`player`). That keeps the
credentials out of a plain copy of the flash, but not from somebody with the
device in hand, who can read the ID from the chip. What a device can do about
that depends on its SoC, and Zephyr offers it in two layers.

Signed images
*************

MCUboot starts the player and checks its signature first: an image that was
not signed with the key of the project does not run. Built with sysbuild, the
bootloader comes with the image, for any board Zephyr supports:

.. code-block:: sh

   export ZSPOT_IMAGE_KEY=~/zspot-keys/image_key.pem
   west build --sysbuild -p -b <board> zspot/app
   west flash

``app/sysbuild.conf`` picks MCUboot in its single-slot mode, since the player
has no update mechanism, with EC P-256 signatures; ``app/Kconfig.sysbuild``
takes the key from ``ZSPOT_IMAGE_KEY``. Without the variable the build signs
with MCUboot's development key, which everybody has: for anything beyond a
try-out, make a key once and keep it out of the repository and backed up,
since a device only ever takes images signed with it:

.. code-block:: sh

   imgtool keygen -k ~/zspot-keys/image_key.pem -t ecdsa-p256

``imgtool`` is in the MCUboot module that the manifest brings
(``bootloader/mcuboot/scripts/imgtool.py``), or ``pip install imgtool``.

This guards the player against a corrupted or a foreign image. It does not
guard it against somebody with the device: without the layer below, the
bootloader itself can be replaced, and the flash read.

Hardware secure boot and flash encryption
*****************************************

The second layer is the SoC's: a root of trust in the chip that only starts a
bootloader signed with a key burned into its fuses, and flash encryption that
makes the flash unreadable off the chip. Both are irreversible once enabled,
both need the bootloader to enable them, and both are specific to the SoC.

Zephyr does not provide them for the Espressif SoCs at the time of writing:
its build of MCUboot has neither, and its SoC tree carries only the
beginnings (the emulation of eFuses in flash). On the player's board the ROM
therefore starts whatever is in the flash, and the protection of the stored
credentials remains the one above. When Zephyr gains the features, the signed
image and its key are the part that stays the same; what is added is the
bootloader that enables them and, for flash encryption, an image that writes
the flash in the blocks the encryption needs.
