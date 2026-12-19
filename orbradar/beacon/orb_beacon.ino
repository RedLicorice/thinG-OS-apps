// ORB RADAR beacon: one orb for the treasure hunt. Any ESP32 with BLE (an ESP32-C3 SuperMini is small and cheap).
// Set ORB to 1 .. 7, flash it with the Arduino IDE (the board package "esp32" 3.x), and hide it with a battery.
// The orb sends the name ORB-<n> 10 times a second; the LED blinks at each second so you know that it runs.
#include <BLEDevice.h>
#include <BLEAdvertising.h>

#define ORB     1    // the number of this orb: 1 .. 7
#define LED_PIN 8    // the LED of an ESP32-C3 SuperMini (it lights at LOW); -1 = no LED

void setup()
{
    char name[8];
    snprintf(name, sizeof name, "ORB-%d", ORB);
    BLEDevice::init(name);
    BLEDevice::setPower(ESP_PWR_LVL_N0);  // 0 dBm: about 30 m in the open
    BLEAdvertising *adv = BLEDevice::getAdvertising();
    BLEAdvertisementData data;
    data.setFlags(0x06);  // (general discoverable, no classic Bluetooth)
    data.setName(name);
    adv->setAdvertisementData(data);
    adv->setMinInterval(160);  // 100 ms (units of 0.625 ms)
    adv->setMaxInterval(160);
    adv->start();
    if (LED_PIN >= 0) {
        pinMode(LED_PIN, OUTPUT);
    }
}

void loop()
{
    if (LED_PIN >= 0) {
        digitalWrite(LED_PIN, LOW);
        delay(30);
        digitalWrite(LED_PIN, HIGH);
    }
    delay(970);
}
