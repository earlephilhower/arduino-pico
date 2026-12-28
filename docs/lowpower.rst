Low Power (Sleep and Dormant)
=============================

The ``LowPower`` library puts the RP2040 or RP2350 into a low power state and wakes it up again from a timer or a
GPIO.  It is a thin Arduino wrapper over the Pico SDK ``pico_low_power`` library, plus the work the Arduino core
needs after a wake (restoring the CPU clock, restoring pin state).

.. code:: cpp

    #include <LowPower.h>

    void setup() {
        Serial1.begin(115200);
        pinMode(15, INPUT_PULLUP);
    }

    void loop() {
        Serial1.println("sleeping 5 seconds");
        Serial1.flush();
        LowPower.sleepFor(5000);                // light sleep, timer wake

        Serial1.println("dormant until GP15 goes low");
        Serial1.flush();
        LowPower.dormantUntilPin(15, FALLING);  // oscillators off, pin wake
    }

Modes
-----

**Sleep** gates most clocks.  The SDK's sleep leaves the oscillators and PLLs running, which is where most of the
sleep current goes.  On RP2040 and on the RP2350's ARM cores the library therefore runs the system from the crystal
and stops the system PLL and the ring oscillator around ``sleepFor`` and both forms of ``sleepUntilPin`` (about
1.3 ms of extra wake time).  What else is stopped depends on USB, and is decided at every sleep:

* ``NO_USB`` build: the USB PLL, the USB clock and the ADC clock are stopped too, and the USB pins D+ / D- are pulled
  down for the length of the sleep (the USB PHY's receivers float otherwise and draw about 0.25 mA each).
* USB build with a host using USB (connected and not suspended): the USB PLL and clock keep running, so the
  ``Serial`` port stays connected.
* USB build with no host: stopped as with ``NO_USB``; all clocks are back before the call returns, so a cable plugged
  in during a sleep enumerates normally.
* With Adafruit TinyUSB (``USE_TINYUSB``) USB is always treated as in use.  The RP2350's RISC-V cores use the SDK's
  sleep unchanged (no clock gating there).

Light sleep keeps the system timer, and therefore ``millis()``, running.

**Dormant** stops the oscillators and PLLs.  It can only be woken by a GPIO (or, with a suitable low-frequency
clock, a timer) and restarts more slowly (the crystal has to start again, about 73 ms on an RP2040).  USB is shut
down while dormant.

Every function returns ``0`` on success or a negative Pico SDK error code (``PICO_ERROR_*``, see ``pico/error.h``).

API
---

.. code:: cpp

    int sleepFor(uint32_t ms);
    int sleepUntilPin(pin_size_t pin, PinStatus mode);                       // LOW, HIGH, RISING, FALLING
    int sleepUntilPin(pin_size_t pin, PinStatus mode, uint32_t timeoutMs);   // pin or timeout
    int dormantUntilPin(pin_size_t pin, PinStatus mode);
    int dormantFor(uint32_t ms);
    void keepRunning(uint32_t mask);   // KR_PWM, KR_PIO, KR_UART0, KR_UART1, KR_ADC, KR_DMA: keep these running in sleepFor / sleepUntilPin
    void keepPins(uint64_t mask);
    void setPinRestore(bool restore);
    uint32_t lastSleepMs() const;
    WakeReason wakeReason() const;     // LowPower.WAKE_NONE, LowPower.WAKE_PIN, LowPower.WAKE_TIMER

``CHANGE`` is not supported as a wake condition (``PICO_ERROR_INVALID_ARG``).

+-------------------------+---------------------------+-----------------------------------------+
| Call                    | RP2040 (Pico, Pico W)     | RP2350 (Pico 2, Pico 2 W)               |
+=========================+===========================+=========================================+
| ``sleepFor``,           | yes                       | yes                                     |
| ``sleepUntilPin``       |                           |                                         |
| (with or without        |                           |                                         |
| timeout)                |                           |                                         |
+-------------------------+---------------------------+-----------------------------------------+
| ``dormantUntilPin``     | yes                       | yes                                     |
+-------------------------+---------------------------+-----------------------------------------+
| ``dormantFor``          | only with an external     | yes, using the always-on timer on the   |
|                         | clock, see below          | low-power oscillator                    |
+-------------------------+---------------------------+-----------------------------------------+
| Minimum ``dormantFor``  | 2000 ms                   | 10 ms                                   |
+-------------------------+---------------------------+-----------------------------------------+

Shorter ``dormantFor`` requests return ``PICO_ERROR_INVALID_ARG``.  The RP2040 has no always-on timer that survives
dormant, so ``dormantFor`` needs a 32 kHz-class clock fed into GPIO 20 or 22 and registered with
``low_power_set_external_clock_source()`` before the call; without it ``PICO_ERROR_PRECONDITION_NOT_MET`` is
returned.  ``dormantUntilPin`` needs no extra hardware.  The RP2350's switched-core power-down (the SDK's "P-state"
calls) is not wrapped by this library.

Pins
----

Before going dormant every GPIO is put into its lowest-leakage state (pulls off, input off, output disconnected),
except the wake pin, pins routed to a UART (so a TX line does not float), pins routed to I2C (parking them leaves the
controller unusable until ``Wire.end()`` / ``begin()``), and the pins you list with ``keepPins(mask)`` (bit *n* =
GPIO *n*).  The state of the parked pins is saved and **restored after the wake**; ``setPinRestore(false)`` leaves
them parked.  Light sleep never parks pins.

The wake pin must be configured by the sketch before the call (``pinMode(15, INPUT_PULLUP)`` for a button to
ground); on the RP2350 an untouched pad stays isolated from the input logic and never produces the event.

A pin routed to a UART can be the wake pin (``dormantUntilPin(1, FALLING)`` with ``Serial1`` on GP1; the start bit
is the edge).  With ``dormantUntilPin`` the byte that causes the wake is **lost** (the UART clock is stopped and the
byte is over before the clocks are back): send a dummy byte first, wait for the wake and then send the data.  With
``sleepUntilPin`` the wake byte is received normally.

Waking on a pin or a timeout
----------------------------

``sleepUntilPin(pin, mode, timeoutMs)`` ends at whichever comes first; ``LowPower.wakeReason()`` tells which:

.. code:: cpp

    int rc = LowPower.sleepUntilPin(15, FALLING, 60000);
    if (rc == 0 && LowPower.wakeReason() == LowPower.WAKE_PIN) {
        // the button / radio IRQ
    } else {
        // 60 s heartbeat
    }

* ``WAKE_PIN`` and ``WAKE_TIMER`` are also what the other calls report; ``WAKE_NONE`` before the first call and after
  a call that failed.  The names belong to the library object, so they cannot clash with constants of your own.
* With ``LOW`` or ``HIGH`` and the pin already in that state the call returns at once with ``WAKE_PIN``.  If the pin
  and the timeout coincide either reason may be reported (never both).  ``timeoutMs`` of 0 is invalid.
* Pins set up with ``attachInterrupt()`` keep working after every sleep and dormant call (the library does not
  touch the core's GPIO interrupt handler); do not use the wake pin itself for ``attachInterrupt()`` as well.

``millis()`` and ``micros()`` use the system timer, which **stops in dormant**: dormant time does not appear in them.
Light sleep keeps it running.  ``lastSleepMs()`` describes the last call: the *requested* time after a successful
``sleepFor`` / ``dormantFor``, the *measured* time after ``sleepUntilPin``, ``LowPower.SLEEP_UNKNOWN``
(``0xFFFFFFFF``) after ``dormantUntilPin`` (no time reference while dormant), and ``0`` after an error or before the
first call.

Current
-------

Whole-board current at VSYS, mean of INA226 results (0.1 ohm shunt, 25 uA steps, the board's regulator included, so
the chip alone uses less).  The INA226 zero reading was -0.075 mA: add that to the RP2040 Pico column.  The
Pico was measured at 133 MHz without USB, the Pico W at 133 MHz with a 3.7 V supply (a switching regulator draws more
current from a lower supply for the same power: compare in mW, not mA).  ``NO_USB``, nothing attached, WiFi never
started:

+--------------------------------------------+---------------+---------------+
| RP2040                                     | Pico          | Pico W        |
+============================================+===============+===============+
| running (delay loop)                       | 19.7 mA       | 26.1 mA       |
+--------------------------------------------+---------------+---------------+
| ``sleepFor``, SDK sleep (PLLs left on)     | 7.9 mA        |               |
+--------------------------------------------+---------------+---------------+
| ``sleepFor`` / ``sleepUntilPin``           | 0.8 mA        | 1.4 - 1.5 mA  |
+--------------------------------------------+---------------+---------------+
| same, USB build with no host               | 1.1 mA        | 1.8 mA        |
+--------------------------------------------+---------------+---------------+
| same, USB build with a host using USB      | 3.1 mA        |               |
+--------------------------------------------+---------------+---------------+
| ``dormantUntilPin``                        | 0.8 mA        | 1.2 mA        |
+--------------------------------------------+---------------+---------------+

Dormant uses 0.07 to 0.2 mA less than light sleep but costs about 18 uC more per wake (the crystal restart), so it
pays off for sleeps longer than roughly 0.1 to 0.3 s, at the price of a wake in about 73 ms instead of 4 to 6 ms.

+--------------------------------------------+------------------------------------+
| RP2350 (Pico 2, Pico 2 W), 150 MHz         | Board current                      |
+============================================+====================================+
| running (delay loop)                       | 15.6 mA (Pico 2), 17.0 mA (2 W)    |
+--------------------------------------------+------------------------------------+
| ``sleepFor``                               | 2.2 to 4.3 mA                      |
+--------------------------------------------+------------------------------------+
| ``sleepUntilPin``, with or without timeout | 1.6 to 4.7 mA                      |
+--------------------------------------------+------------------------------------+
| ``dormantUntilPin``, ``dormantFor``        | 3.3 to 3.9 mA                      |
+--------------------------------------------+------------------------------------+
| the SDK's switched-core power-down         | 0.15 mA (not wrapped by the        |
|                                            | library; the wake is a reboot)     |
+--------------------------------------------+------------------------------------+

On the RP2350 prefer light sleep: dormant is no lower (the regulator only enters its low-power mode in a power-state
change).  The light sleep floor is steady within one sleep but differs from sleep to sleep in steps of about 0.6 mA
(the cause is not known; a plain Pico 2 shows the same, so it is not the CYW43), and the first sleep after a reset
can cost about 1.7 mA more.  The RISC-V cores have no clock gating: light sleep draws about 6 to 9.5 mA.

Caveats
-------

* **RP2350-E9**: a GPIO input with its internal pull-down enabled can latch high.  The library's pin parking clears it,
  and so does a wake pin on an idle-high line.  A wake pin that relies on the internal pull-down and a RISING edge
  (a button to 3.3 V) can stay high after the button is released and then not wake again: use an external
  pull-down, or wake on FALLING with a pull-up.
* **WiFi on a Pico W / Pico 2 W.**  A station that is connected before the sleep is still connected after it (the
  library keeps the CYW43 pins through dormant and ``sleepFor`` holds the WiFi driver's lock until the clocks are
  back); the cost is the chip: about 48 mA asleep while connected.  ``WiFi.end()`` leaves the network but does not
  power the chip off (about 19 mA); with WiFi never started the board draws what a board without WiFi does.
  To sleep without the chip's current, call ``WiFi.powerOff()`` before the sleep and ``WiFi.powerOn()`` after the
  wake (Pico 2 W: about 4.4 mA in ``sleepFor`` with the chip off).  ``powerOn()`` reloads the chip's firmware and
  re-joins the last network, which takes about 7 s or more, so it pays for sleeps longer than about 9 s.  Sockets do
  not survive and Bluetooth stops too; see :doc:`Powering the WiFi Chip Off <wifi>`.
* **USB.**  ``sleepFor`` does not affect USB.  Dormant disconnects it: the board re-attaches about 0.6 s after the
  wake, the host sees the port disappear, and output printed just before or in the first second after the wake can be
  lost.  Do not call ``Serial.end()`` / ``begin()`` after a wake.  Log anything important after a dormant wake on a
  UART.  Early RP2040 chips (B0/B1) can hit a rare panic in the SDK's USB enumeration workaround (RP2040-E5) when the
  host re-enumerates after a dormant wake (about 1 in 100 wakes on one board); builds without USB (``NO_USB``) and
  RP2040 B2 / RP2350 chips are not affected.
* **Clocks.**  The SDK wakes into its default clocks; the library re-applies the core's ``F_CPU`` setting (and the
  matching core voltage and PSRAM timing) so peripherals configured before the sleep keep working.  The UART clock is
  gated while sleeping (unless ``keepRunning()`` keeps it, see below): call ``Serial1.flush()`` before the call and do not expect to receive data during sleep.
* **Peripherals** configured before the call keep working afterwards without ``begin()``: UART, SPI, I2C,
  ``SerialPIO``, PIO programs (``tone()``), ADC, and PWM (``analogWrite`` stops while dormant and resumes at the same
  frequency and duty).
* **Bluetooth (BLE) on a Pico W / Pico 2 W.**  Advertising and an established connection survive every sleep and dormant
  call: tested on a Pico 2 W with a laptop connected, the link stayed up through ``sleepFor`` of 1, 3 and 10 s,
  ``sleepUntilPin`` and ``dormantUntilPin``, and reads and notifications worked right after each wake (the link layer runs
  in the CYW43, so even a sleep longer than the 9.6 s supervision timeout the laptop chose did not drop it).  Like WiFi it needs the driver's
  lock held around the sleep, which the library does for every call.
* **FreeRTOS: not supported.**  In a build with ``Tools->Operating System->FreeRTOS SMP`` every sleep and dormant call returns
  ``PICO_ERROR_NOT_PERMITTED`` and does nothing.  FreeRTOS owns the tick (SysTick), the second core and the WiFi driver's
  tasks, which the calls change underneath it.  Tested on a Pico 2 W: with plain tasks light sleep worked, but the FreeRTOS
  tick does not run asleep (tick counts, ``vTaskDelay()`` and timeouts do not include the sleep); with ``setup1()`` /
  ``loop1()`` defined or a connected WiFi chip light sleep hung; after a dormant wake the tick never ran again.  Use
  ``vTaskDelay()`` or the SDK's own sleep with FreeRTOS.
* **Both cores.**  With ``setup1()`` / ``loop1()`` the library idles the other core around the call and resumes it
  after the wake; the lowest currents need single-core sketches.
* **Flashing a dormant chip.**  A dormant chip cannot be reached over SWD and an upload fails.  Reset it through the
  RUN pin, use BOOTSEL, or wake it first; keep a startup delay at the start of ``setup()`` so a board can always be
  re-flashed.

Wake latency (RP2040 at 133 MHz, from the start of a UART wake byte to the first output): ``dormantUntilPin`` about
73 ms, ``sleepUntilPin`` about 4 to 6 ms, ``sleepFor`` and the timeout form return at the requested time (about 1 ms late).

Keeping peripherals running in light sleep
------------------------------------------

``sleepFor()`` and ``sleepUntilPin()`` gate the clocks of every peripheral except the timer (and UART0 and USB in the pin forms)
and run the system clock from the 12 MHz crystal with the PLLs stopped.  A PWM output, a PIO program, an ADC capture or UART1 left running
therefore stops, and a byte that arrives on UART0 while the chip wakes can be damaged because the clocks restart while it is being received.
``LowPower.keepRunning(mask)`` keeps selected peripherals running; ``keepRunning(0)``, the default, is the normal gated sleep.
Dormant ignores it (the oscillators are off).  Any non-zero mask leaves the system clock on PLL_SYS, so the kept peripherals run at their
normal rate; the price is the PLL, about 4 mA on a Pico 2 W.

* ``KR_PWM`` (all PWM slices), ``KR_PIO`` (PIO0, PIO1 and, on the RP2350, PIO2), ``KR_UART1``, ``KR_DMA``.
* ``KR_ADC`` keeps the ADC, the DMA clock and PLL_USB (the ADC's clock): sampling and DMA transfers continue.
* ``KR_UART0`` keeps UART0 (``Serial1``) running in ``sleepFor()`` as well, and makes a wake on the UART's RX pin
  (``sleepUntilPin(1, FALLING)`` with ``Serial1`` on GP1) deliver the first byte intact: 8 of 8 bytes intact at 115200 baud with
  ``KR_UART0``, the first byte lost in every run without it.

Measured on a Pico 2 W (150 MHz, 3.7 V, 12 s ``sleepFor`` per case, 1 kHz PWM or PIO square wave observed on a pin, a 6000-sample DMA
capture of the ADC temperature sensor, a 16-byte UART1 loopback at 9600 baud; the plain sleep varies by about 0.4 mA between runs):

+-------------------------------------+---------------------------------+------------------------------+
| ``keepRunning`` mask                | works                           | extra current in the sleep   |
+=====================================+=================================+==============================+
| 0 (normal gated sleep)              | -                               | 2.6 to 3.0 mA total          |
+-------------------------------------+---------------------------------+------------------------------+
| any mask, nothing running           | -                               | +3.9 mA (PLL_SYS stays on)   |
+-------------------------------------+---------------------------------+------------------------------+
| ``KR_PWM``                          | 1000.0 Hz, 50 % (8 runs)        | +0.7 mA                      |
+-------------------------------------+---------------------------------+------------------------------+
| ``KR_PIO``                          | 1000 Hz square wave             | +1.6 mA (one run +3.3 mA)    |
+-------------------------------------+---------------------------------+------------------------------+
| ``KR_UART1``                        | 16 of 16 bytes intact           | +0.15 mA                     |
+-------------------------------------+---------------------------------+------------------------------+
| ``KR_ADC``                          | 6000 of 6000 samples valid      | +5 mA (PLL_USB for clk_adc)  |
+-------------------------------------+---------------------------------+------------------------------+
| ``KR_UART0``                        | 8 of 8 wake bytes intact        | none beyond the PLL          |
+-------------------------------------+---------------------------------+------------------------------+

A kept peripheral makes the sleep a 7 to 12 mA one, so a timed wake loop (sleep, do the work, sleep) is often cheaper than a continuous
peripheral.  On the RP2350's RISC-V cores the library does not stop the PLLs at all, so the mask only keeps the peripheral clocks.  Not
measured on the RP2040.  The mask has no effect on the CYW43 handling: the driver's lock is held around every sleep either way.

Running slowly: setRunSpeed()
-----------------------------

Sleeping is the cheapest way to wait.  When the sketch has to stay awake but has little to do (waiting for a
serial line, blinking, polling a sensor), the CPU can run slower:

.. code-block:: c++

    int LowPower.setRunSpeed(LowPower.RUN_FULL | RUN_48M | RUN_12M | RUN_6M);   // one of them; 0 or PICO_ERROR_*
    LowPower.runSpeed();                                                       // the current one
    LowPower.setRunSpeedCallback(void (*fn)(LowPowerClass::RunSpeed));        // see below

* ``RUN_FULL`` is the board's ``F_CPU`` with everything on (the default after every boot).  ``RUN_48M`` runs
  PLL_SYS at 48 MHz.  ``RUN_12M`` and ``RUN_6M`` run from the 12 MHz crystal (divided for 6 MHz) with PLL_SYS and the
  ring oscillator stopped ("slim"), and with ``NO_USB`` also PLL_USB and ``clk_usb``.  The ADC keeps a clock, so
  ``analogRead()`` works in every preset.  A build with the USB stack keeps PLL_USB, ``clk_usb`` and ``clk_adc`` on in
  the slim presets (about 1.5 to 2.5 mA more).
* The baud rates of ``Serial1`` / ``Serial2`` (UART0 / UART1) and the I2C clocks of ``Wire`` / ``Wire1`` are set
  again after every change (the library reads them back from the hardware).  ``SPI`` re-times itself on every
  transaction, ``analogWrite()`` computes its divider on every call (call it again after a change), ``tone()`` reads the
  speed on every call, ``millis()``, ``micros()`` and ``delay()`` are not affected.  PIO programs, ``SerialPIO``,
  ``Servo``, I2S and a PWM frequency set with ``analogWriteFreq()`` keep the divider they were started with and run at a
  different rate: start them again from the callback of ``setRunSpeedCallback()``, which runs after every change and after
  every sleep that restored a slow speed (``SerialPIO``: ``end()`` and ``begin()`` with the same baud rate).
* Every sleep call brings the chip back to ``RUN_FULL`` first and restores the current run speed after the wake.
* ``PICO_ERROR_NOT_PERMITTED``: while USB is in use (the USB stack is connected and not suspended), in a build without
  light-sleep clock gating (RP2350 RISC-V), in a build with FreeRTOS (the system clock sets FreeRTOS's tick rate), and for every speed except ``RUN_FULL`` while the WiFi chip of a Pico W /
  Pico 2 W is powered, which includes Bluetooth, since both use the same chip (its PIO SPI only works at full speed: a joined connection stopped answering at 48 MHz and a join
  started at 48 MHz failed).  Call ``WiFi.powerOff()`` first, run slowly, go back to ``RUN_FULL``, then ``WiFi.powerOn()``
  (do not call ``WiFi.begin()`` at a slow speed).
* Code runs from flash at the new clock.  The core voltage is not part of the API: the measured floors below are for a
  sketch that wants to call ``vreg_set_voltage()`` itself (on the RP2350 lower the brown-out threshold first, it
  defaults to 0.946 V and resets the chip below that).

Measured (INA226 means at VSYS, 3.7 V, no USB, ``Serial1`` and the loopbacks checked after every change; a task of
2 million float iterations as the CPU load):

+-------------------+--------------+---------+-----------+-----------+-----------------+
| Pico 2 W, 150 MHz | idle (delay) | busy    | SPI 1 MHz | task time | energy per task |
+===================+==============+=========+===========+===========+=================+
| ``RUN_FULL``      | 17.3 mA      | 20.4 mA | 20.3 mA   | 0.23 s    | 4.6 mC          |
+-------------------+--------------+---------+-----------+-----------+-----------------+
| ``RUN_48M``       | 8.4 mA       | 9.5 mA  | 9.5 mA    | 0.71 s    | 6.8 mC          |
+-------------------+--------------+---------+-----------+-----------+-----------------+
| ``RUN_12M``       | 3.4 mA       | 3.6 mA  | 3.7 mA    | 2.87 s    | 10.4 mC         |
+-------------------+--------------+---------+-----------+-----------+-----------------+
| ``RUN_6M``        | 3.0 mA       | 3.1 mA  | 3.1 mA    | 5.82 s    | 18.0 mC         |
+-------------------+--------------+---------+-----------+-----------+-----------------+

The plain Pico 2 (1.1 V core, PLL_USB and the ring oscillator stopped) measured 15.6 / 7.4 / 2.5 /
1.7 mA idle at 150 / 48 / 12 / 6 MHz; the Pico W (RP2040, 125 MHz default) 25 / 14 / 3.1 / 2.4 mA idle at 125 /
48 / 12 / 6 MHz.  With the USB stack in the build the slim presets of a Pico 2 W idle at 4.9 mA (12 MHz) and 4.2 mA (6 MHz).
A lower core voltage helps at the high speeds on the RP2040 (125 MHz: 25 mA at 1.1 V, 21 mA at 0.9 V; 0.85 V hangs;
48 and 12 MHz hang at 0.80 V) and was not worth much on the RP2350 (0.9 V ran at 150 MHz, 0.8 V at 48 MHz and below).

**Sleeping beats running slowly.**  A task costs more charge the slower it runs (the 2 M iteration task above: 4.6 mC
at full speed, 18 mC at 6 MHz), and the sleep floor of the board (Pico 2 W 2.7 to 4.5 mA light sleep, Pico W 1.6 mA,
plain Pico 2 about 2.5 mA, RP2350 deep sleep 0.2 mA) is at or below the idle current of the slim presets.  Racing a
task at full speed and sleeping for the rest of a period used 34 mC per 14 s on the Pico W against 46 mC at 12 MHz.
Use ``setRunSpeed()`` where the CPU cannot wait: it takes an idle sketch from 17 to 3 mA, not further.

Examples
--------

* ``SleepForSerial1`` - sleep 5 seconds in a loop, reporting over ``Serial1``.
* ``SleepPinOrTimeout`` - light sleep until a pin or a timeout.
* ``DormantUntilPin`` - go dormant until GP15 is pulled low.
* ``KeepRunningPWM`` - keep a PWM output running during a ``sleepFor``.
* ``RunSpeedIdle`` - stay awake at 6 MHz and print once a second.
