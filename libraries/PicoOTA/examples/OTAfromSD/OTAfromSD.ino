// This example overwrites itself with a serial blinker sketch using OTA
// on SD.  You need to update your SD pins below ot it won't be able to
// access the card.
//
// Ensure you've set Tools->OTA Location->SD Card, or the OTA bootloader won't
// speak to your SD card!
//
// Note that the uploaded serialblink.ino doesn't define the OTA pins so
// the blink/BLINK OTA'd app won't be able to use SD to update.  Your apps
// should always include the OTASD_* macros to define the pinout so this
// doesn't happen (but since the pins are unknown at the time of me building
// this demo, I didn't)
//
// Released to the public domain December w026 by Earle F. Philhower, III

#include <SD.h>
#include <SoftwareSPI.h>
#include "serialblink.h"

#ifdef __OTASD

// Define your SD pinout here.
#if 0
// SparkFun Thing Plus RP2350
#define _SCK   2
#define _MOSI  3
#define _MISO  4
#define _CS    9
#else
// My personal all-in-one test board
#define _SCK 10
#define _MOSI 11
#define _MISO 12
#define _CS 13
#endif

// This block of #define macros is needed to "sign" the binary so OTA knows the pinout,
// and should be in every sketch supporting OTA over SD
OTASD_SCK(_SCK);
OTASD_MOSI(_MOSI);
OTASD_MISO(_MISO);
OTASD_CS(_CS);

// We use SoftwareSPI just because it can do any pinout. You can use HW SPI as well.
SoftwareSPI softSPI(_SCK, _MISO, _MOSI); // No CS, we use software controlled CS for SD

void setup() {
  Serial.begin(115200);
  delay(5000);
  
  if (!SD.begin(_CS, softSPI)) {
      Serial.println("Unable to open SD card, is the pinout correct and is there a card installed?");
      return;
  }
  Serial.printf("Writing OTA image of blinker...");
  File f = SD.open("firmware.bin", "w");
  if (sizeof(serialblink) != f.write(serialblink, sizeof(serialblink))) {
    Serial.printf("Unable to write OTA binary.  Is the SD card present and formatted?\n");
    return;
  }
  f.close();
  SD.end();
  Serial.printf("done\n\n");
  Serial.printf("Rebooting in 5 seconds, should begin blinker instead of this app...\n");
  delay(5000);
  rp2040.reboot();
}

void loop() {
}

#else
void setup() {
}

void loop() {
  Serial.println("Enable Tools->OTA Location->SD Card for this example");
  delay(1000);
}
#endif
