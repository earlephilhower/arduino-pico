/*
    BLE advertising demo for boards whose Bluetooth controller is an
    ESP32-C6 co-processor attached over an ESP-Hosted-FG SPI link
    (e.g. the iLabs Challenger RP2350 WiFi6/BLE6).

    Select the "ESP Hosted" option in the board's WiFi-type menu and
    "IPv4 + Bluetooth" in the IP/Bluetooth stack menu.  Bluetooth then
    runs over the same SPI link as WiFi: both may be initialized in
    either order, and BLE keeps working while WiFi is in use.

    The sketch advertises a named BLE peripheral and prints the
    controller's public address; any scanner should see it, e.g.
    "bluetoothctl scan on" on Linux or the nRF Connect app on a phone.

    Note: the C6 is a Bluetooth Low Energy only controller.  Classic
    Bluetooth (SerialBT, A2DP, ...) is not available on this path.
*/

#ifndef ESPHOSTSPI
#error This example requires an ESP-Hosted-FG WiFi/BT chip to be defined, see the documentation
// For example, add this to your boards.local.txt:
// rpipico.build.extra_flags=-DESPHOST_RESET=D5 -DESPHOST_HANDSHAKE=D7 -DESPHOST_DATA_READY=D6 -DESPHOST_CS=D1 -DESPHOSTSPI=SPI
#endif

#include <BLE.h>

void setup() {
  Serial.begin(115200);
  delay(4000); // let USB CDC enumerate before the first print

  Serial.println("Starting Bluetooth over the ESP-Hosted link...");
  BLE.begin("pico-ble");
  BLE.startAdvertising();

  Serial.print("Advertising as \"pico-ble\", controller address ");
  Serial.println(BLE.address().toString());
}

void loop() {
  // Advertise in the background; BLE is serviced by the core.
  delay(1000);
}
