SD Card OTA Updates
===================

Introduction
~~~~~~~~~~~~

For devices in the field without wired or wireless connectivity, israndard OTA <ota> is not an option.
For these devices, updates can be performed using an onboard SD card to transfer the new image in-situ.
Applications need very slight modifications to enable this capability, and they must be built with a
special OTASD option, both of which are described below.


Power Fail Safety
~~~~~~~~~~~~~~~~~

Like normal OTA, this update should survive power failure because it never rewrites blocks which are
already written.  If the OTA bootloader doesn't change (and it normally does not) then the 3 flash
sectors containing it are never touched.  A power failure will simply cause the OTA to restart the
update from scratch.

Security Disclaimer
~~~~~~~~~~~~~~~~~~~

No guarantees as to the level of security provided for your application by the following methods is
implied.  Please refer to the GNU LGPL license associated for this project for full disclaimers.
If you do find security weaknesses, please don't hesitate to contact the maintainers or supply pull
requests with fixes.

NOTE: While standard OTA <ota> updates can be protected with a private signing key (ensuring only the
owner has the capability to update them), SD card based updates allow anyone with physical access to
the device to update the firmware.  Since physical access is required to put in an SD card, this doesn't
introduce really any additional vulnerabilities.  If a bad actor already has access to your device,
it's game over anyway because they could use normal BOOTSEL updates, OpenOCD, etc. to change firmware.

Enabling OTA-Over-SD
~~~~~~~~~~~~~~~~~~~~

Two steps need to be performed to enable OTA using SD interface:

* The application must write the proper SD pinout to flash when run using ``PicoOTA``
* The SD OTA bootloader must be selected during build (``Tools->OTA Location->SD Card``) and firmware uploaded using traditional methods

SD OTA is then triggered on every reset/power on.  If no SD card is present, or there is no firmware
file on the card, boot into your application continues normally.

Modifying Application to Set SD Card Pins
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Because there are an almost infinite number of possible ways to hook up a SD card to the Pico, the
application needs to tell the OTA bootloader which pins to use before it can be used.  Do this by
adding the ``PicoOTA`` include to your application and calling the ``picoOTA.setPinout`` method
at the beginning of ``setup``.

.. code:: cpp

    #include <PicoOTA.h>
    ...
    void setup() {
        // Running on a SparkFun ThingPlus RP2350, your own pins will vary
        picoOTA.setPinout(2 /*sck*/, 3 /*mosi*/, 4 /*miso*/, 9 /*cs*/);
        ...

``picoOTA.setPinout(SCK, MOSI, MISO, CS)`` will first check to see if those values are already written.
If they are, then nothing is done and no flash writes are performed.  If they aren't, the flash is
written once to provide OTA with the information it needs.

If this call is not added to sketches using SD OTA, then the OTA bootloader will never read from flash.

Note that, like all other calls in the core, these are the ``GP`` pins from the chip and not necessarily
the pins on the PCB.  Consult schematics or silkscreen for the proper settings for your device.


Selecting SD OTA Bootloader
~~~~~~~~~~~~~~~~~~~~~~~~~~~

In the Arduino IDE simply choose the ``Tools->OTA Location->SD Card`` menu item and rebuild your
updated sketch and upload using traditional methods.

For Platform.IO add the following code to your INI file 

.. code:: ini

        ; Enable SD OTA, be sure to add picoOTA.setPinout to app
        build_flags = -DPIO_FRAMEWORK_ARDUINO_OTA_SD

Updating from SD Card
~~~~~~~~~~~~~~~~~~~~~

A DOS formatted SD card of less than 2TB with asingle partition is required.  Only SDV2 cards are
supported.  That's been the standard for well over a decade, so practically all cards over 1GB are
built to support it.

Copy the **BIN** file of your application (i.e. ``sketch_xxxx.ino.bin``) from the Arduino/Platform.IO
build directory to the root directory of your SD card, renaming it to ``firmware.bin``.  If you don't
rename the file, the OTA bootloader will not find it and your update will fail.

Safely eject the SD card and then install it in your device.  Reboot the device, either by removing
power, using a ``RESET`` button, or through ``rp2040.reboot()`` in your application somehow.

The OTA will attempt to mount the card and open ``firmware.bin``.  If that's successful (again, make
sure you've added ``picoOTA.setPinout()`` to your sketch), it will verify that the BIN is for the
current CPU (RP2040 or RP2350).  If it isn't, or you mistakenly placed some other file (i.e. the ELF
or UF2 file), the file will be ignored and boot will continue without update.

The update may take a few seconds because the SD interface is run at ~4MHz and the code itself
is optimized for small size, not performance.  Once the update is completed, OTA will:

* Rename ``firmware.cur`` to ``firmware.old``, if it exists
* Rename the new ``firmware.bin`` to ``firmware.cur`` (ensuring it won't be reflashed again)

It's a good itea to verify that the SD card update is functioning properly before deploying a
device into the field!
