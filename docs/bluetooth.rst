Bluetooth on PicoW Support
==========================

Enabling Bluetooth
------------------
To enable Bluetooth (BT), use the ``Tools->IP/Bluetooth Stack`` menu.  It
requires around 80KB of flash and 20KB of RAM when enabled.

Both Bluetooth Classic and BluetoothBLE are enabled in ``btstack_config.h``.

Included Bluetooth Libraries
----------------------------
You may use the ``KeyboardBT``, ``MouseBT``, or ``JoystickBT`` to emulate a
Bluetooth Classic HID device using the same API as their USB versions.

You may use the ``KeyboardBLE``, ``MouseBLE``, or ``JoystickBLE`` to emulate a
Bluetooth Low Energy (BLE) HID device using the same API as their USB versions.

The ``SerialBT`` library implements a very simple SPP (Serial Port Profile)
Serial-compatible port.

Connect and use Bluetooth peripherals with the PicoW using the
``BluetoothHIDMaster`` library.

``BluetoothAudio`` (A2DP) is also supported, both sink and source.

Writing Custom Bluetooth Applications
-------------------------------------
You may also write full applications using the ``BTStack`` standard callback
method, but please be aware that the Raspberry Pi team has built an
interrupt-driven version of the BT execute loop, so there is no need
to actually call ``btstack_run_loop_execute`` because the ``async_context``
handler will do it for you.

**Do not call ``cyw43_arch_init``** in your code, either, as that
is part of the PicoW variant booting process.

For many BTStack examples, you simply need call the included
``btstack_main()`` and make sure that ``hci_power_control(HCI_POWER_ON);`` is
called afterwards to start processing (in the background).

Locking Requirements
--------------------

You will also need to acquire the BT ``async_context`` system lock before
calling any BTStack APIs.  The proper way to do this is using the
RAII locking object ``BluetoothLock`` which handles FreeRTOS and non-OS
cases

.. code :: c++

  {
      BluetoothLock lock;  // Creating this object on the stack grabs the lock and ensures it's released on exit of this block
      ... Call BTStack APIs ...
  } // The lock is automatically released

Note that if you need to modify the system ``btstack_config.h`` file, do so
in the ``include`` directory and rebuild the Pico SDK static library.
Otherwise the change will not take effect in the precompiled code, leading
to really bad behavior.

Bluetooth over ESP-Hosted (ESP32-C6)
------------------------------------

Boards whose WiFi/Bluetooth co-processor is an ESP32-C6 running
`esp-hosted-fg <https://github.com/esp-rust-compute/esp-hosted-fg>`_
(e.g. the iLabs Challenger RP2350 WiFi6/BLE6) get Bluetooth over the
same SPI link that carries WiFi, using the very same BTstack-based APIs
described above - no code changes to a Pico W BLE sketch are needed.

To enable it, pick both options in the board's menus:

* ``Tools->WiFi type`` (or equivalent) = ``ESP Hosted``
* ``Tools->IP/Bluetooth Stack`` = ``IPv4 + Bluetooth``

The C6's HCI traffic is multiplexed over the ESP-Hosted SPI link next
to the WiFi data, so WiFi and Bluetooth coexist and may be initialized
in either order (``WiFi.begin()`` before ``BLE.begin()`` or the other
way around).  Bluetooth is serviced from the main loop, from ``delay()``
and ``yield()`` (so apps that spin in a bare ``while``/``for`` with a
``delay()`` still make HCI progress), and - when WiFi is linked - from
the lwIP background pump as well: BLE keeps running while user code
blocks inside ``WiFiClient`` calls.  This works in both the non-OS and
the FreeRTOS builds.

What works: everything in the ``BLE`` library (peripheral and central
role, GATT server/client, notifications, pairing/bonding during a
session) plus the raw ``BluetoothHCI``/BTstack callback API, as
demonstrated by ``lwIP_ESPHost/examples/BLE_ESPHosted``.

What does not: Bluetooth Classic.  The C6 firmware on these boards is
a BLE-only controller, so ``SerialBT``, ``BluetoothAudio`` (A2DP) and
the Classic HID libraries are unavailable on this path even though the
stack menu says "Bluetooth".  Bonding keys are kept in RAM only and do
not survive a reboot.
