/*
    Bluetooth HCI packet handler class

    Copyright (c) 2024 Earle F. Philhower, III <earlephilhower@yahoo.com>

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

#include <Arduino.h>
#include "btstack.h"
#include <list>
#include <memory>

#include "BluetoothHCI.h"
#include "BluetoothLock.h"
// Textual include on purpose (dependency scanner ignores #ifdef): a sketch
// using BluetoothHCI over ESP-Hosted must link the ESPHost driver.  With
// ESPHOST_BT undefined, esphosted_bt.h's entry points are no-ops and
// CEspControl.h is not referenced, keeping the CYW43/Pico W build as before.
#include <CEspControl.h>
#include <esphosted_bt.h>

#define CCALLBACKNAME _BTHCICB
#include <ctocppcallback.h>


#define PACKETHANDLERCB(class, cbFcn) \
  (_BTHCICB<void(uint8_t, uint16_t, uint8_t*, uint16_t), __COUNTER__>::func = std::bind(&class::cbFcn, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4), \
   static_cast<btstack_packet_handler_t>(_BTHCICB<void(uint8_t, uint16_t, uint8_t*, uint16_t), __COUNTER__ - 1>::callback))

void BluetoothHCI::setBLEName(const char *name) {
    if (_att) {
        free(_att);
        _att = nullptr;
    }
    _att = (uint8_t *)malloc(1 + 0x0a + 0x0d + 0x08 + strlen(name) + 0x02);
    uint8_t *ptr = _att;
    const uint8_t head[] = {
        // ATT DB Version
        1,
        // 0x0001 PRIMARY_SERVICE-GAP_SERVICE
        0x0a, 0x00, 0x02, 0x00, 0x01, 0x00, 0x00, 0x28, 0x00, 0x18,
        // 0x0002 CHARACTERISTIC-GAP_DEVICE_NAME - READ
        0x0d, 0x00, 0x02, 0x00, 0x02, 0x00, 0x03, 0x28, 0x02, 0x03, 0x00, 0x00, 0x2a
    };
    memcpy(ptr, head, sizeof(head));
    ptr += sizeof(head);
    *ptr++ = 8 + strlen(name); // len of item
    *ptr++ = 0x00;
    *ptr++ = 0x02;
    *ptr++ = 0x00;
    *ptr++ = 0x03;
    *ptr++ = 0x00;
    *ptr++ = 0x00;
    *ptr++ = 0x2a;
    memcpy(ptr, name, strlen(name));
    ptr += strlen(name);
    // End it
    *ptr++ = 0x00;
    *ptr++ = 0x00;

#if defined(DEBUG_RP2040_PORT)
    String attHex;
    for (size_t i = 0; i < 1 + 0x0a + 0x0d + 0x08 + strlen(name) + 0x02; i++) {
        char hex[4];
        snprintf(hex, sizeof(hex), "%02X ", _att[i]);
        attHex += hex;
    }
    DEBUGBT("ATTDB: %s", attHex.c_str());
#endif
}

void BluetoothHCI::install() {
    BluetoothLock l;
    hci_set_inquiry_mode(INQUIRY_MODE_RSSI_AND_EIR);

    //    hci_set_master_slave_policy(1);
    //    gap_discoverable_control(1);

    // Register for HCI events.
    hci_event_callback_registration.callback = PACKETHANDLERCB(BluetoothHCI, hci_packet_handler);
    hci_add_event_handler(&hci_event_callback_registration);

    // BLE set our visible name
    if (_att) {
        att_server_init(_att, nullptr, nullptr);
    }
}


// Pump the ESP-Hosted SPI link + BTstack while busy-waiting for HCI events.
// Compiles away unless Bluetooth-over-ESP-Hosted is built in.
#ifdef ESPHOST_BT
#define ESPHOSTED_BT_PUMP() esphostedBtLoop()
#else
#define ESPHOSTED_BT_PUMP() do {} while (0)
#endif

void BluetoothHCI::begin() {
    // ESP-Hosted controller: pull the driver glue in and bring up the link +
    // BTstack transport before hci_power_control below (no-op on the
    // CYW43/Pico W path).  Bail out if the link never came up: BTstack is
    // uninitialized then.
    esphostedBtGlueInstall();
    if (!esphostedBtInit()) {
        return;
    }
    _running = true;
    hci_power_control(HCI_POWER_ON);
}

void BluetoothHCI::uninstall() {
    BluetoothLock b;
    hci_remove_event_handler(&hci_event_callback_registration);
    _running = false;
    free(_att);
    _att = nullptr;
}

bool BluetoothHCI::running() {
    return _hciRunning;
}

std::vector<BTDeviceInfo> BluetoothHCI::scan(uint32_t mask, int scanTimeSec, bool async, void (*idleFcn)(void *), void *idleFcnData) {
    _scanMask = mask;
    _btdList.reserve(MAX_DEVICES_TO_DISCOVER);
    _btdList.clear();
    if (!_running) {
        return _btdList;
    }
    _scanning = true;
    while (!_hciRunning) {
        DEBUGBT("HCI::scan(): Waiting for HCI to come up");
        ESPHOSTED_BT_PUMP();
        delay(10);
    }
    int inquiryTime = (scanTimeSec * 1000) / 1280; // divide by 1.280
    if (!inquiryTime) {
        inquiryTime = 1;
    }
    DEBUGBT("HCI::scan(): inquiry start");
    // Only need to lock around the inquiry start command, not the wait
    {
        BluetoothLock b;
        gap_inquiry_start(inquiryTime);
    }
    if (async) {
        return _btdList;
    }

    while (_scanning) {
        if (idleFcn) {
            idleFcn(idleFcnData);
        }
        ESPHOSTED_BT_PUMP();
        delay(10);
    }
    DEBUGBT("HCI::scan(): inquiry end, start name requests");
    for (auto &e : _btdList) {
        if (!e.name()[0]) {
            _requested = &e;
            do {
                BluetoothLock l;
                gap_remote_name_request(e.address(), e.pageScanRepetitionMode(), e.clockOffset() | 0x8000);
            } while (0);
            while (_requested) {
                delay(10);
                asm volatile("" ::: "memory");
            }
        }
    }
    DEBUGBT("HCI::scan() end name requests");
    return _btdList;
}

std::vector<BTDeviceInfo> BluetoothHCI::scanBLE(uint32_t uuid, int scanTimeSec, void (*idleFcn)(void *), void *idleFcnData) {
    _scanMask = uuid;
    _btdList.reserve(MAX_DEVICES_TO_DISCOVER);
    _btdList.clear();
    if (!_running) {
        return _btdList;
    }
    _scanning = true;
    while (!_hciRunning) {
        DEBUGBT("HCI::scanBLE(): Waiting for HCI to come up");
        ESPHOSTED_BT_PUMP();
        delay(10);
    }
    uint32_t inquiryTime = scanTimeSec * 1000;
    if (!inquiryTime) {
        inquiryTime = 1000;
    }
    DEBUGBT("HCI::scan(): BLE advertise inquiry start");
    // Only need to lock around the inquiry start command, not the wait
    do {
        BluetoothLock b;
        gap_set_scan_params(0, 75, 50, 0);  // TODO - anything better for these params?
        gap_start_scan();
    } while (0);
    uint32_t scanStart = millis();

    while (_scanning && ((millis() - scanStart) < inquiryTime)) {
        if (idleFcn) {
            idleFcn(idleFcnData);
        }
        ESPHOSTED_BT_PUMP();
        delay(10);
    }
    DEBUGBT("HCI::scanBLE(): inquiry end");
    do {
        BluetoothLock l;
        gap_stop_scan();
    } while (0);

    return _btdList;
}

void BluetoothHCI::scanFree() {
    _btdList.clear();
    _btdList.shrink_to_fit();
}

void BluetoothHCI::parse_advertisement_data(uint8_t *packet) {
    bd_addr_t address;
    gap_event_advertising_report_get_address(packet, address);
    int address_type = gap_event_advertising_report_get_address_type(packet);
    int8_t rssi = gap_event_advertising_report_get_rssi(packet);
    uint8_t adv_size = gap_event_advertising_report_get_data_length(packet);
    const uint8_t * adv_data = gap_event_advertising_report_get_data(packet);
    uint16_t uuid = 0;
    const char *nameptr = nullptr;
    int namelen = 0;

    ad_context_t context;
    uint8_t uuid_128[16];
    for (ad_iterator_init(&context, adv_size, (uint8_t *)adv_data) ; ad_iterator_has_more(&context) ; ad_iterator_next(&context)) {
        uint8_t data_type    = ad_iterator_get_data_type(&context);
        uint8_t size         = ad_iterator_get_data_len(&context);
        const uint8_t * data = ad_iterator_get_data(&context);

        int i;
        // Assigned Numbers GAP

        switch (data_type) {
        case BLUETOOTH_DATA_TYPE_FLAGS:
            // show only first octet, ignore rest
            //for (i=0; i<8;i++){
            //    if (data[0] & (1<<i)){
            //        printf("%s; ", flags[i]);
            //    }

            //}
            break;
        case BLUETOOTH_DATA_TYPE_INCOMPLETE_LIST_OF_16_BIT_SERVICE_CLASS_UUIDS:
        case BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_16_BIT_SERVICE_CLASS_UUIDS:
        case BLUETOOTH_DATA_TYPE_LIST_OF_16_BIT_SERVICE_SOLICITATION_UUIDS:
            for (i = 0; i < size; i += 2) {
                uint16_t thisuuid = little_endian_read_16(data, i);
                if (!_scanMask || (_scanMask == thisuuid)) {
                    uuid = thisuuid;
                }
            }
            break;
        case BLUETOOTH_DATA_TYPE_INCOMPLETE_LIST_OF_32_BIT_SERVICE_CLASS_UUIDS:
        case BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_32_BIT_SERVICE_CLASS_UUIDS:
        case BLUETOOTH_DATA_TYPE_LIST_OF_32_BIT_SERVICE_SOLICITATION_UUIDS:
            for (i = 0; i < size; i += 4) {
                uint32_t thisuuid = little_endian_read_32(data, i);
                if (!_scanMask || (_scanMask == thisuuid)) {
                    uuid = thisuuid;
                }
            }
            break;
        case BLUETOOTH_DATA_TYPE_INCOMPLETE_LIST_OF_128_BIT_SERVICE_CLASS_UUIDS:
        case BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_128_BIT_SERVICE_CLASS_UUIDS:
        case BLUETOOTH_DATA_TYPE_LIST_OF_128_BIT_SERVICE_SOLICITATION_UUIDS:
            // Unhandled yet
            reverse_128(data, uuid_128);
            break;
        case BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME:
            if (!nameptr) {
                nameptr = (const char *)data;
                namelen = size;
            }
            break;

        case BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME:
            nameptr = (const char *)data;
            namelen = size;
            break;
        case BLUETOOTH_DATA_TYPE_TX_POWER_LEVEL:
            break;
        case BLUETOOTH_DATA_TYPE_SLAVE_CONNECTION_INTERVAL_RANGE:
            break;
        case BLUETOOTH_DATA_TYPE_SERVICE_DATA:
            break;
        case BLUETOOTH_DATA_TYPE_PUBLIC_TARGET_ADDRESS:
        case BLUETOOTH_DATA_TYPE_RANDOM_TARGET_ADDRESS:
            reverse_bd_addr(data, address);
            break;
        case BLUETOOTH_DATA_TYPE_APPEARANCE:
            // https://developer.bluetooth.org/gatt/characteristics/Pages/CharacteristicViewer.aspx?u=org.bluetooth.characteristic.gap.appearance.xml
            break;
        case BLUETOOTH_DATA_TYPE_ADVERTISING_INTERVAL:
            break;
        case BLUETOOTH_DATA_TYPE_3D_INFORMATION_DATA:
            break;
        case BLUETOOTH_DATA_TYPE_MANUFACTURER_SPECIFIC_DATA: // Manufacturer Specific Data
            break;
        case BLUETOOTH_DATA_TYPE_CLASS_OF_DEVICE:
        case BLUETOOTH_DATA_TYPE_SIMPLE_PAIRING_HASH_C:
        case BLUETOOTH_DATA_TYPE_SIMPLE_PAIRING_RANDOMIZER_R:
        case BLUETOOTH_DATA_TYPE_DEVICE_ID:
        case BLUETOOTH_DATA_TYPE_SECURITY_MANAGER_OUT_OF_BAND_FLAGS:
        default:
            DEBUGBT("Advertising Data Type 0x%2x not handled yet", data_type);
            break;
        }
    }

    if (uuid) {
        bool seen = false;
        for (auto itr = _btdList.begin(); (itr != _btdList.end()) && !seen; itr++) {
            if (!memcmp(itr->address(), address, sizeof(address))) {
                seen = true;
            }
        }
        if (!seen) {
            BTDeviceInfo btd(uuid, address, address_type, rssi, nameptr ? nameptr : "", nameptr ? namelen : 0);
            if (_btdList.size() < MAX_DEVICES_TO_DISCOVER) {
                _btdList.push_back(btd);
            }
        }
    }
}

void BluetoothHCI::hci_packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;

    if (packet_type != HCI_EVENT_PACKET) {
        return;
    }

    bd_addr_t address;
    uint32_t cod;
    int8_t rssi;
    const char *name;
    char name_buffer[241];
    int pageScanRepetitionMode;
    int clockOffset;
    uint32_t passkey;

    switch (hci_event_packet_get_type(packet)) {
    case  BTSTACK_EVENT_STATE:
        _hciRunning = (btstack_event_state_get_state(packet) == HCI_STATE_WORKING);
        break;

    case HCI_EVENT_PIN_CODE_REQUEST:
        hci_event_pin_code_request_get_bd_addr(packet, address);
        DEBUGBT("HCI_EVENT_PIN_CODE_REQUEST from %02X:%02X:%02X:%02X:%02X:%02X, replying with fixed PIN 0000", address[0], address[1], address[2], address[3], address[4], address[5]);
        // Fixed PIN for legacy pairing (SSP disabled for classic HID keyboards
        // that require authenticated security, e.g. Logitech K380).
        gap_pin_code_response(address, "0000");
        break;

    case HCI_EVENT_USER_PASSKEY_NOTIFICATION:
        passkey = hci_event_user_passkey_notification_get_numeric_value(packet);
        DEBUGBT("Bluetooth pairing passkey: %06lu", (unsigned long)passkey);
        if (_passkeyCB) {
            _passkeyCB(passkey);
        } else {
            // Default, print to Serial...something needs to be done!
            Serial.printf("\r\n********\r\nType %lu and press ENTER on your keyboard to pair\r\n", passkey);
        }
        break;

    case HCI_EVENT_AUTHENTICATION_COMPLETE:
        DEBUGBT("HCI_EVENT_AUTHENTICATION_COMPLETE status=0x%02X", hci_event_authentication_complete_get_status(packet));
        break;

    case HCI_EVENT_LINK_KEY_NOTIFICATION:
        DEBUGBT("HCI_EVENT_LINK_KEY_NOTIFICATION link_key_type=%d", packet[24]); // TODO - this doesn't seem to be broken out in BTStack, verify
        break;

    case HCI_EVENT_ENCRYPTION_CHANGE:
        DEBUGBT("HCI_EVENT_ENCRYPTION_CHANGE status=0x%02X enabled=%d", hci_event_encryption_change_get_status(packet), hci_event_encryption_change_get_encryption_enabled(packet));
        // TODO - This should be handled by BTStack internals!
        // hci.c is supposed to auto-send this once encryption comes up -- its response
        // is what unblocks any L2CAP channel waiting on GAP_EVENT_SECURITY_LEVEL (e.g.
        // HID control/interrupt PSMs). On this precompiled classic stack it sometimes
        // never gets sent, stalling the connection ~20s until the peer disconnects us.
        // Request it ourselves as a workaround.
        if (hci_event_encryption_change_get_status(packet) == 0 && hci_event_encryption_change_get_encryption_enabled(packet)) {
            hci_send_cmd(&hci_read_encryption_key_size, hci_event_encryption_change_get_connection_handle(packet));
        }
        break;

    case GAP_EVENT_INQUIRY_RESULT:
        if (!_scanning) {
            return;
        }
        gap_event_inquiry_result_get_bd_addr(packet, address);
        cod = gap_event_inquiry_result_get_class_of_device(packet);
        if (gap_event_inquiry_result_get_rssi_available(packet)) {
            rssi = gap_event_inquiry_result_get_rssi(packet);
        } else {
            rssi = -128;
        }
        if (gap_event_inquiry_result_get_name_available(packet)) {
            int name_len = gap_event_inquiry_result_get_name_len(packet);
            memcpy(name_buffer, gap_event_inquiry_result_get_name(packet), name_len);
            name_buffer[name_len] = 0;
            name = name_buffer;
        } else {
            name = "";
        }
        pageScanRepetitionMode = gap_event_inquiry_result_get_page_scan_repetition_mode(packet);
        clockOffset = gap_event_inquiry_result_get_clock_offset(packet);
        DEBUGBT("HCI: Scan found '%s', COD 0x%08X, RSSI %d, MAC %02X:%02X:%02X:%02X:%02X:%02X", name, (unsigned int)cod, rssi, address[0], address[1], address[2], address[3], address[4], address[5]);
        if ((_scanMask & cod) == _scanMask) {
            // Sometimes we get multiple reports for the same MAC, so remove any old reports since newer will have newer RSSI
            bool updated = false;
            for (auto itr = _btdList.begin(); (itr != _btdList.end()) && !updated; itr++) {
                if (!memcmp(itr->address(), address, sizeof(address))) {
                    // Sometimes the name is missing on reports, so if we found it once preserve it
                    if (!name_buffer[0] && itr->name()[0]) {
                        strcpy(name_buffer, itr->name());
                    }
                    _btdList.erase(itr);
                    updated = true;
                }
            }
            BTDeviceInfo btd(cod, address, rssi, name, pageScanRepetitionMode, clockOffset);
            if (_btdList.size() < MAX_DEVICES_TO_DISCOVER) {
                _btdList.push_back(btd);
            }
        }
        break;

    case GAP_EVENT_INQUIRY_COMPLETE:
        DEBUGBT("GAP_EVENT_INQUIRY_COMPLETE");
        _scanning = false;
        break;

    case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE:
        if (!_requested) {
            DEBUGBT("Error: HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE without active request");
            return; // How'd we get here?
        }
        hci_event_remote_name_request_complete_get_bd_addr(packet, address);
        if (!memcmp(_requested->address(), address, 6)) {
            if (hci_event_remote_name_request_complete_get_status(packet) == 0) {
                DEBUGBT("Received name: '%s'", hci_event_remote_name_request_complete_get_remote_name(packet));
                strcpy(_requested->_name, hci_event_remote_name_request_complete_get_remote_name(packet));
            } else {
                DEBUGBT("Failed to get name: page timeout");
            }
        }
        _requested = nullptr;
        asm volatile("" ::: "memory");
        break;

    case GAP_EVENT_ADVERTISING_REPORT:
        if (_scanning) {
            parse_advertisement_data(packet);
        }
        break;

    case HCI_EVENT_DISCONNECTION_COMPLETE:
        if (_disconnectCB) {
            _disconnectCB();
        }
        _hciConn = HCI_CON_HANDLE_INVALID;
        DEBUGBT("HCI Disconnected");
        break;

    case HCI_EVENT_META_GAP:
        // wait for connection complete
        if (hci_event_gap_meta_get_subevent_code(packet) != GAP_SUBEVENT_LE_CONNECTION_COMPLETE) {
            break;
        }
        DEBUGBT("HCI Connected");
        _hciConn =  gap_subevent_le_connection_complete_get_connection_handle(packet);
        if (_smPair) {
            DEBUGBT("Requesting pairing");
            sm_request_pairing(_hciConn);
        }
        break;

    default:
        break;
    }
}
