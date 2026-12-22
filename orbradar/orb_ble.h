#pragma once
// THE LABELS of ORB RADAR: the name and a guess of the type of a Bluetooth LE device from its advertising data, for
// the layer BLE; the type text of a WiFi access point. Plain C with no OS calls (tests/unit/test_orb_ble.c).
//
// THE GUESS, the most specific sign first (the public layouts; the ids of the Bluetooth SIG):
// - Apple (manufacturer data 0x004C, the Continuity messages of furiousMAC): 0x07 AirPods (proximity pairing),
//   0x02 iBeacon, 0x0B Apple Watch, 0x09 AirPlay, 0x0E iPhone hotspot, 0x06 HomeKit, 0x05 AirDrop, 0x0C Handoff,
//   0x0F / 0x10 an Apple phone or computer, 0x12 Find My (a phone or a Mac; the tags go to the layer TRACKERS);
// - Microsoft (0x0006): 0x01 a Windows PC (CDP beacon), 0x03 Swift Pair;
// - the service data: 0xFE2C Google Fast Pair, 0xFEAA Eddystone, 0xFE95 Xiaomi (MiBeacon);
// - the appearance (0x19): its category (phone, computer, watch, ...);
// - a 16-bit service UUID: heart rate, HID, cycling, environment, thermometer;
// - the company id of the manufacturer data: the name of a common one.
// No sign: no type (the label is then the end of the address).
#include <stdbool.h>
#include <stdint.h>

#define OB_NAME 24  // the bytes of a name or a type with its end 0
typedef struct {
    char name[OB_NAME];  // the advertised name (complete or short), "" = none in this packet
    char type[OB_NAME];  // the type guess, "" = none
} ob_info_t;

// The name and the type of an advertising packet (d: the AD structures, n bytes).
void ob_parse(const uint8_t *d, int n, ob_info_t *o);
// The label of a device: its name, else its type, else "BLE " and the last two bytes of its address (addr[0] is the
// last byte of the address, the order of the packet).
void ob_label(const char *name, const char *type, const uint8_t addr[6], char *out, int n);
// The type text of a WiFi access point: its channel and its security (auth: wifi_auth_mode_t of ESP-IDF), for example
// "CH 6 WPA2".
void ob_wifi_type(int ch, int auth, char *out, int n);
// The address as text, the first byte first: addr in the order of the packet (rev = true: addr[5] is the first byte,
// a BLE address) or in the order of the air (rev = false: a WiFi BSSID). out: 18 bytes.
void ob_addr(const uint8_t addr[6], bool rev, char *out);
