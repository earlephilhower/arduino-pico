Servo Library
=============

A hardware-based servo controller is provided using the ``Servo`` library.
It utilizes the PIO state machines and generates the appropriate servo
control pulses, glitch-free and jitter-free (within crystal limits).

Up to 8 Servos can be controlled in parallel on the RP2040 and up to 12 on
the RP2350, assuming no other tasks require the use of a PIO machine.
``attach()`` returns -1 when there is no free PIO state machine left.

See the Arduino standard
`Servo documentation <https://www.arduino.cc/reference/en/libraries/servo/>`_
for detailed usage instructions.  There is also an included ``sweep`` example.

Pulse Width Defaults
--------------------
The defaults in the Servo library (1000us for 0 degrees and 2000us for 180
degrees) are conservatively set to avoid damage in the case of over-driving.
Many 180 degree servos need about 500us to 2400us for their full range, so
with the defaults they only turn about 90 degrees.  The pulse widths of
individual servos, especially the no-name or clones, occasionally need tweaking.

You can set the min and max servo pulse width in the attach command, here with
the default values used in most Arduino cores:

.. code:: cpp

    myServo.attach(D3, 544, 2400);

If the servo hums or gets warm at one end of its range it is pushing against its
end stop.  Raise the minimum or lower the maximum until it is quiet.
