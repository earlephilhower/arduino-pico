// This example overwrites itself with a serial blinker sketch using OTA that 
// has been compressed with GZIP
// In general, you will get a file from the Internet, over a serial port, etc.
// and not include it in a header like we do here for simplicity.
//
// You need to have at least 256K of filesystem configured in
// Tools->Flash Size
//
// Released to the public domain August 2022 by Earle F. Philhower, III

#include <PicoOTA.h>
#include <LittleFS.h>
#include "serialblink.gz.h"

static_assert(FS_END - FS_START >= 128 * 1024, "Set the filesystem size to 128K or larger to run");

void setup() {
  Serial.begin(115200);
  delay(5000);

  Serial.printf("Writing OTA image of blinker...");
  LittleFS.format();
  LittleFS.begin();
  File f = LittleFS.open("blink.gz.bin", "w");
  if (sizeof(serialblink_gz) != f.write(serialblink_gz, sizeof(serialblink_gz))) {
    Serial.printf("Unable to write OTA binary.  Is the filesystem size set?\n");
    return;
  }
  f.close();
  Serial.printf("done\n\n");
  Serial.printf("Programming OTA commands...");
  picoOTA.begin();
  picoOTA.addFile("blink.gz.bin");
  picoOTA.commit();
  LittleFS.end();
  Serial.printf("done\n\n");
  Serial.printf("Rebooting in 5 seconds, should begin blinker instead of this app...\n");
  delay(5000);
  rp2040.reboot();
}

void loop() {
}
