// The labels of ORB RADAR (see orb_ble.h).
#include "orb_ble.h"
#include <stdio.h>
#include <string.h>

static uint16_t u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

typedef struct {
    uint16_t key;
    const char *text;
} pair_t;

static const char *find(const pair_t *t, int n, uint16_t key)
{
    for (int i = 0; i < n; i++) {
        if (t[i].key == key) {
            return t[i].text;
        }
    }
    return NULL;
}

// the Apple messages, the most specific first (the order is the rank)
static const pair_t APPLE[] = {
        {0x07, "AIRPODS"},        {0x02, "IBEACON"},      {0x0B, "APPLE WATCH"},   {0x09, "AIRPLAY"},
        {0x0E, "IPHONE HOTSPOT"}, {0x06, "HOMEKIT"},      {0x05, "APPLE AIRDROP"}, {0x0C, "APPLE HANDOFF"},
        {0x0F, "APPLE DEVICE"},   {0x10, "APPLE DEVICE"}, {0x12, "APPLE FIND MY"},
};
#define N_APPLE ((int)(sizeof APPLE / sizeof APPLE[0]))

// the company ids of the manufacturer data (the Bluetooth SIG)
static const pair_t COMPANY[] = {
        {0x004C, "APPLE"},  {0x0006, "MICROSOFT"}, {0x0075, "SAMSUNG"},   {0x00E0, "GOOGLE"},
        {0x0087, "GARMIN"}, {0x0059, "NORDIC"},    {0x02E5, "ESPRESSIF"}, {0x009E, "BOSE"},
        {0x012D, "SONY"},   {0x0157, "HUAMI"},     {0x027D, "HUAWEI"},    {0x038F, "XIAOMI"},
        {0x0171, "AMAZON"}, {0x000F, "BROADCOM"},  {0x000D, "TI"},        {0x0499, "RUUVI"},
};
// the 16-bit service UUIDs
static const pair_t SERVICE[] = {
        {0x180D, "HEART RATE"},  {0x1812, "KEYBOARD/MOUSE"}, {0x1816, "BIKE SENSOR"}, {0x181A, "ENV SENSOR"},
        {0x1809, "THERMOMETER"}, {0xFE2C, "FAST PAIR"},      {0xFEAA, "EDDYSTONE"},   {0xFE95, "XIAOMI"},
};
// the categories of the appearance (its value >> 6)
static const pair_t LOOK[] = {
        {1, "PHONE"},   {2, "COMPUTER"},      {3, "WATCH"},       {4, "CLOCK"},
        {5, "DISPLAY"}, {6, "REMOTE"},        {7, "GLASSES"},     {8, "TAG"},
        {9, "KEYRING"}, {10, "MEDIA PLAYER"}, {13, "HEART RATE"}, {15, "KEYBOARD/MOUSE"},
};
#define N_OF(t) ((int)(sizeof(t) / sizeof((t)[0])))

// the rank of the signs (a higher one wins)
enum {
    R_COMPANY = 1,
    R_SERVICE,
    R_LOOK,
    R_SDATA,
    R_MS,
    R_APPLE,  // (+ the place in APPLE: the first one is the most specific)
};

static void take(ob_info_t *o, int *best, int rank, const char *text)
{
    if (text && rank > *best) {
        *best = rank;
        snprintf(o->type, sizeof o->type, "%s", text);
    }
}

// the manufacturer data v (vn bytes: the company id, then its data)
static void maker(const uint8_t *v, int vn, ob_info_t *o, int *best)
{
    const uint16_t co = u16(v);
    if (co == 0x004C) {
        for (int k = 2; k + 1 < vn;) {  // (type, length, value, ...)
            for (int i = 0; i < N_APPLE; i++) {
                if (APPLE[i].key == v[k]) {
                    take(o, best, R_APPLE + N_APPLE - i, APPLE[i].text);
                }
            }
            k += 2 + v[k + 1];
        }
    } else if (co == 0x0006 && vn >= 3) {
        take(o, best, R_MS, v[2] == 0x01 ? "WINDOWS PC" : v[2] == 0x03 ? "SWIFT PAIR" : NULL);
    }
    take(o, best, R_COMPANY, find(COMPANY, N_OF(COMPANY), co));
}

void ob_parse(const uint8_t *d, int n, ob_info_t *o)
{
    memset(o, 0, sizeof *o);
    int best = 0;
    for (int i = 0; i + 1 < n;) {
        const int len = d[i];
        if (len == 0 || i + 1 + len > n) {
            break;
        }
        const int type = d[i + 1], vn = len - 1;
        const uint8_t *v = &d[i + 2];
        if ((type == 0x09 || (type == 0x08 && !o->name[0])) && vn > 0) {  // (the complete name wins)
            const int k = vn < OB_NAME - 1 ? vn : OB_NAME - 1;
            memcpy(o->name, v, (size_t)k);
            o->name[k] = 0;
        } else if (type == 0xFF && vn >= 2) {
            maker(v, vn, o, &best);
        } else if (type == 0x16 && vn >= 2) {
            take(o, &best, R_SDATA, find(SERVICE, N_OF(SERVICE), u16(v)));
        } else if (type == 0x19 && vn >= 2) {
            take(o, &best, R_LOOK, find(LOOK, N_OF(LOOK), (uint16_t)(u16(v) >> 6)));
        } else if (type == 0x02 || type == 0x03) {
            for (int k = 0; k + 1 < vn; k += 2) {
                take(o, &best, R_SERVICE, find(SERVICE, N_OF(SERVICE), u16(v + k)));
            }
        }
        i += 1 + len;
    }
}

void ob_label(const char *name, const char *type, const uint8_t addr[6], char *out, int n)
{
    if (name[0]) {
        snprintf(out, (size_t)n, "%s", name);
    } else if (type[0]) {
        snprintf(out, (size_t)n, "%s", type);
    } else {
        snprintf(out, (size_t)n, "BLE %02X:%02X", addr[1], addr[0]);
    }
}

void ob_addr(const uint8_t addr[6], bool rev, char *out)
{
    for (int i = 0; i < 6; i++) {
        snprintf(out + 3 * i, 4, i < 5 ? "%02X:" : "%02X", addr[rev ? 5 - i : i]);
    }
}

void ob_wifi_type(int ch, int auth, char *out, int n)
{
    // (the values of wifi_auth_mode_t: open, WEP, WPA, WPA2, WPA/WPA2, WPA2 enterprise, WPA3, WPA2/WPA3)
    static const char *const AUTH[] = {"OPEN", "WEP", "WPA", "WPA2", "WPA2", "WPA2-ENT", "WPA3", "WPA3"};
    snprintf(out, (size_t)n, "CH %d %s", ch,
             auth >= 0 && auth < (int)(sizeof AUTH / sizeof AUTH[0]) ? AUTH[auth] : "SECURE");
}
