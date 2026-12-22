/*
    WiFi <-> LWIP driver for the CYG43 chip on the Raspberry Pico W

    Copyright (c) 2022 Earle F. Philhower, III <earlephilhower@yahoo.com>

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Lesser General Public
    License as published by the Free Software Foundation; either
    version 2.1 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Lesser General Public License for more details.

    You should have received a copy of the GNU Lesser General Public
    License along with this library; if not, write to the Free Software
    Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
*/

#include "CYW43shim.h"
#include <lwip/netif.h>
extern "C" {
#include <cyw43.h>
#include <cyw43_stats.h>
}
#include <pico/cyw43_arch.h>
#include <Arduino.h>

// From cyw43_ctrl.c
#define WIFI_JOIN_STATE_KIND_MASK (0x000f)
#define WIFI_JOIN_STATE_ACTIVE  (0x0001)
#define WIFI_JOIN_STATE_FAIL    (0x0002)
#define WIFI_JOIN_STATE_NONET   (0x0003)
#define WIFI_JOIN_STATE_BADAUTH (0x0004)
#define WIFI_JOIN_STATE_AUTH    (0x0200)
#define WIFI_JOIN_STATE_LINK    (0x0400)
#define WIFI_JOIN_STATE_KEYED   (0x0800)
#define WIFI_JOIN_STATE_ALL     (0x0e01)

netif *CYW43::_netif = nullptr;
netif *CYW43::_netifAP = nullptr;

struct netif *__getCYW43Netif() {
    return CYW43::_netif;
}

struct netif *__getCYW43NetifByItf(int itf) {
    if (itf == 1) {
        return CYW43::_netifAP;
    }
    return CYW43::_netif;
}

CYW43::CYW43(int8_t cs, arduino::SPIClass& spi, int8_t intrpin) {
    (void) cs;
    (void) spi;
    (void) intrpin;
    // Static _netif and _netifAP are initialized at file scope; don't reset here
    // to avoid clobbering a pointer already set by another instance.
    bzero(_bssid, sizeof(_bssid));
}

bool CYW43::begin(const uint8_t* address, netif* netif) {
    (void) address;
    _self = &cyw43_state;

    if (!_ap) {
        _netif = netif;
        _itf = 0;
        cyw43_arch_enable_sta_mode();
        cyw43_wifi_get_mac(_self, _itf, netif->hwaddr);

        auto authmode = CYW43_AUTH_WPA2_AES_PSK;
        if (_password == nullptr) {
            authmode = CYW43_AUTH_OPEN;
        }

        // An open network has no password: never strlen() a null pointer
        const size_t passwordLen = _password ? strlen(_password) : 0;
        
        // Not currently possible to hook up igmp_mac_filter and mld_mac_filter
        // TODO: implement igmp_mac_filter and mld_mac_filter
        // Implement cyw43_set_allmulti(_self, true) using exposed ioctl call (may not be functional in SDK 1.5?)
        uint8_t allmulti_true[] = { 'a', 'l', 'l', 'm', 'u', 'l', 't', 'i', 0, 1, 0, 0, 0 };
        cyw43_ioctl(&cyw43_state, CYW43_IOCTL_SET_VAR, sizeof allmulti_true, allmulti_true, CYW43_ITF_STA);
        // Add MDNS multicast MAC addresses manually, thanks Wikipedia!
        uint8_t mdnsV4[] = {0x01, 0x00, 0x5E, 0x00, 0x00, 0xFB};
        cyw43_wifi_update_multicast_filter(&cyw43_state, mdnsV4, true);
#if LWIP_IPV6
        uint8_t mdnsV6[] = {0x33, 0x33, 0x00, 0x00, 0x00, 0xFB};
        cyw43_wifi_update_multicast_filter(&cyw43_state, mdnsV6, true);
#endif

        // LwipIntfDev creates the netif with its link already up, so dhcp_start() would send the
        // first DISCOVER before the join completes and it would be lost; DHCP would then only
        // retry on lwIP's 2/4/8/16 s backoff. Hold the link down until the join really completes:
        // cyw43_cb_tcpip_set_link_up() then brings it up and lwIP starts DHCP at that moment.
        netif_set_link_down(netif);

        cyw43_wifi_join(&cyw43_state, strlen(_ssid), (const uint8_t *)_ssid, passwordLen, (const uint8_t *)_password, authmode, (_bssid[0] | _bssid[1] | _bssid[2] | _bssid[3] | _bssid[4] | _bssid[5]) ? _bssid : nullptr, CYW43_CHANNEL_NONE);
        uint32_t start = millis();
        while (millis() - start < (long unsigned int)_timeout) {
            auto link = cyw43_wifi_link_status(&cyw43_state, 0);
            if (link != 1) {
                // Some error, we can retry
                cyw43_wifi_join(&cyw43_state, strlen(_ssid), (const uint8_t *)_ssid, passwordLen, (const uint8_t *)_password, authmode, (_bssid[0] | _bssid[1] | _bssid[2] | _bssid[3] | _bssid[4] | _bssid[5]) ? _bssid : nullptr, CYW43_CHANNEL_NONE);
            } else if (cyw43_state.wifi_join_state == 1) {
                // Link state can == 1 even if the negotiation is ongoing.  Check the internal negotiaion state.  When it hits 1 we are actually connected
                // NOTE: cyw43_wifi_join() also sets wifi_join_state to 1 (ACTIVE) when it *starts* a join; the
                // AUTH/LINK/KEYED bits then accumulate and collapse back to 1 when it completes.  So this normally
                // returns while the join is still in progress.  The station link (and DHCP) only comes up once the
                // join really completes, through cyw43_cb_tcpip_set_link_up().
                return true;
            } else {
                delay(50);
            }
        }
        if (cyw43_wifi_link_status(&cyw43_state, 0) == 1) {
            // Now we may have just started a retry and the work is still in progress, or we're connected
            if (cyw43_state.wifi_join_state == 1) {
                return true; // We succeeded
            } else {
                // We're still trying on our last try.  Wait for things to change
                while (true) {
                    if (cyw43_wifi_link_status(&cyw43_state, 0) != 1) {
                        return false;
                    } else if (cyw43_state.wifi_join_state == 1) {
                        return true;
                    } else {
                        delay(50);
                    }
                }
            }
        }
        return false; // We ended above with a failure
    } else {
        _netifAP = netif;
        _itf = 1;
        cyw43_arch_enable_ap_mode(_ssid, _password, _password ? CYW43_AUTH_WPA2_AES_PSK : CYW43_AUTH_OPEN);
        cyw43_wifi_get_mac(_self, _itf, netif->hwaddr);
        return true;
    }
}

void CYW43::end() {
    if (_ap) {
        _netifAP = nullptr;
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_AP);
        cyw43_arch_disable_ap_mode();
    } else {
        _netif = nullptr;
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    }
}

uint16_t CYW43::sendFrame(struct pbuf *p) {
    if (0 == cyw43_send_ethernet(_self, _itf, p->len, (const void *)p->payload, false)) {
        return p->len;
    }
    return 0;
}

uint16_t CYW43::readFrame(uint8_t* buffer, uint16_t bufsize) {
    // This is the polling method, but we hand this thru the interrupts
    (void) buffer;
    (void) bufsize;
    return 0;
}
