// Starts the simple LWIP IPERF (limited v1) server on supported boards
// on PC run `iperf -c <ip> -l <xmit size>`

// Released to the public domain


#if defined(ARDUINO_WIZNET_5100S_EVB_PICO) || defined(ARDUINO_WIZNET_5100S_EVB_PICO2)
#include <W5100lwIP.h>
Wiznet5100lwIP eth(17, SPI, 21);
#define ETHUSED
#elif defined(ARDUINO_WIZNET_5500_EVB_PICO) || defined(ARDUINO_WIZNET_5500_EVB_PICO2)
#include <W5500lwIP.h>
Wiznet5500lwIP eth(17, SPI, 21);
#define ETHUSED
#elif defined(PICO_CYW43_SUPPORTED)
#include <WiFi.h>
#ifndef STASSID
#define STASSID "your-ssid"
#define STAPSK "your-password"
#endif
const char* ssid = STASSID;
const char* password = STAPSK;
WiFiMulti multi;
#define WIFIUSED
#endif

#include "lwip/apps/lwiperf.h"

static void lwiperf_report(void *arg, enum lwiperf_report_type report_type,
                           const ip_addr_t* local_addr, u16_t local_port, const ip_addr_t* remote_addr, u16_t remote_port,
                           u32_t bytes_transferred, u32_t ms_duration, u32_t bandwidth_kbitpsec) {
  LWIP_UNUSED_ARG(arg);
  LWIP_UNUSED_ARG(local_addr);
  LWIP_UNUSED_ARG(local_port);

  Serial.printf("IPERF report: type=%d, remote: %s:%d, total bytes: %" U32_F", duration in ms: %" U32_F", kbits/s: %" U32_F"\n",
                (int)report_type, ipaddr_ntoa(remote_addr), (int)remote_port, bytes_transferred, ms_duration, bandwidth_kbitpsec);
}

void setup() {
  delay(5000);

#if defined(ETHUSED)
  Serial.println();
  Serial.println();
  Serial.println("Starting Ethernet port");

  // Start the Ethernet port
  if (!eth.begin()) {
    Serial.println("No wired Ethernet hardware detected. Check pinouts, wiring.");
    while (1) {
      delay(1000);
    }
  }

  while (!eth.connected()) {
    Serial.print(".");
    delay(500);
  }

  Serial.println("");
  Serial.println("Ethernet connected");
  Serial.println("IP address: ");
  Serial.println(eth.localIP());

#elif defined(WIFIUSED)

  Serial.println();
  Serial.println();
  Serial.print("Connecting to ");
  Serial.println(ssid);

  multi.addAP(ssid, password);

  if (multi.run() != WL_CONNECTED) {
    Serial.println("Unable to connect to network, rebooting in 10 seconds...");
    delay(10000);
    rp2040.reboot();
  }

  Serial.println("");
  Serial.println("WiFi connected");
  Serial.println("IP address: ");
  Serial.println(WiFi.localIP());
#else
  Serial.println("Undefined networking, test will not run.  Check board type.");
#endif

  lwiperf_start_tcp_server_default(lwiperf_report, NULL);

  Serial.println("IPERF server running");
}

void loop() {
}
