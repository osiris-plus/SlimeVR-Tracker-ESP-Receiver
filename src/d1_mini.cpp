#include <Arduino.h>
#include <EEPROM.h>
#include <ESP8266WiFi.h>
#include <espnow.h>

#include "espnow/messages.h"
#include "led.h"

namespace {
constexpr uint8_t channel = 1;
constexpr uint32_t resetWindowMs = 2500;
constexpr uint32_t pairingWindowMs = 60000;
constexpr uint32_t rtcWord = 96; // Leave the first 32 words for the bootloader.
constexpr uint32_t resetMarker = 0x534c5253;
constexpr uint32_t configVersion = 0x534c4d01;
constexpr uint8_t maxTrackers = 16; // Upper nibble of the sensor byte.
LED led;
bool armed = false;
bool pairing = false;
uint32_t pairingStarted;

struct Pairings {
    uint32_t version = configVersion;
    uint8_t count = 0;
    uint8_t mac[maxTrackers][6]{};
} trackers;

struct Frame {
    uint8_t mac[6];
    ESPNowPacketMessage packet;
};
static_assert(sizeof(ESPNowPacketMessage) == 21);

// SDK callbacks and loop() run cooperatively. Never write flash or UART in a callback.
constexpr size_t queueSize = 64;
Frame queue[queueSize];
size_t head = 0, tail = 0;

void receive(uint8_t *mac, uint8_t *data, uint8_t length) {
    if (!length) return;
    const auto type = static_cast<ESPNowMessageHeader>(data[0]);
    if (!((type == ESPNowMessageHeader::Pairing && pairing && length == 1) ||
          (type == ESPNowMessageHeader::Connection && length == 2) ||
          (type == ESPNowMessageHeader::Packet && length == sizeof(ESPNowPacketMessage)))) {
        return;
    }
    const auto next = (head + 1) % queueSize;
    if (next == tail) return;
    memcpy(queue[head].mac, mac, 6);
    memcpy(&queue[head].packet, data, length);
    head = next;
}

void setPairing(bool enabled) {
    pairing = enabled;
    if (enabled) {
        pairingStarted = millis();
        led.sendContinuousBlinks(0.1f, 0.5f);
        Serial.println("# Pairing enabled for 60 seconds");
    } else {
        led.stopBlinking();
        Serial.println("# Pairing disabled");
    }
}

void setResetMarker(bool enabled) {
    uint32_t value = enabled ? resetMarker : 0;
    ESP.rtcUserMemoryWrite(rtcWord, &value, sizeof(value));
    armed = enabled;
}

bool savePairings() {
    EEPROM.put(0, trackers);
    if (EEPROM.commit()) return true;
    Serial.println("# Could not save pairings");
    return false;
}

void writeFrame(const Frame &frame) {
    // One line per sample: SV + hex(MAC, 20-byte payload, XOR) + LF.
    constexpr char hex[] = "0123456789abcdef";
    char line[2 + 2 * (6 + sizeof(frame.packet.data) + 1) + 1] = {'S', 'V'};
    size_t pos = 2;
    uint8_t checksum = 0;
    auto append = [&](uint8_t byte) {
        line[pos++] = hex[byte >> 4];
        line[pos++] = hex[byte & 15];
        checksum ^= byte;
    };
    for (auto byte : frame.mac) append(byte);
    for (auto byte : frame.packet.data) append(byte);
    append(checksum);
    line[pos++] = '\n';
    Serial.write(line, pos);
}

void handle(Frame &frame) {
    uint8_t id = 0;
    while (id < trackers.count && memcmp(trackers.mac[id], frame.mac, 6)) ++id;
    const auto type = frame.packet.header;
    if (type == ESPNowMessageHeader::Packet) {
        // The tracker broadcasts samples, including immediately after pairing.
        if (id < trackers.count && (frame.packet.data[1] >> 4) == id) writeFrame(frame);
        return;
    }

    const bool request = type == ESPNowMessageHeader::Pairing;
    if (request) {
        if (!pairing) return;
        if (id == maxTrackers) {
            Serial.println("# Pairing table full");
            return;
        }
    } else if (id == trackers.count || frame.packet.data[0] != id) {
        return;
    }
    if (!esp_now_is_peer_exist(frame.mac) &&
        esp_now_add_peer(frame.mac, ESP_NOW_ROLE_COMBO, channel, nullptr, 0) != 0) {
        Serial.println("# Could not add peer");
        return;
    }
    if (id == trackers.count) {
        memcpy(trackers.mac[id], frame.mac, 6);
        ++trackers.count;
        if (!savePairings()) {
            --trackers.count;
            return;
        }
    }
    const auto reply = request ? ESPNowMessageHeader::PairingAck : type;
    uint8_t ack[] = {static_cast<uint8_t>(reply), id};
    if (esp_now_send(frame.mac, ack, sizeof(ack)) != 0) {
        Serial.println("# Could not send reply");
        return;
    }
    Serial.printf("# Tracker %u %s\n", id, request ? "paired" : "connected");
    led.sendBlinks(request ? 3 : 2, 0.1f);
}

void status() {
    Serial.printf("# D1 Mini ESP-NOW ready, channel %u, MAC %s, saved %u, pairing %s\n",
                  WiFi.channel(), WiFi.macAddress().c_str(), trackers.count,
                  pairing ? "on" : "off");
}
} // namespace

void setup() {
    Serial.begin(921600);
    Serial.println();
    led.begin();
    uint32_t marker = 0;
    ESP.rtcUserMemoryRead(rtcWord, &marker, sizeof(marker));
    const bool external = ESP.getResetInfoPtr()->reason == REASON_EXT_SYS_RST;
    const bool doubleReset = external && marker == resetMarker;
    setResetMarker(external && !doubleReset);

    EEPROM.begin(sizeof(trackers));
    EEPROM.get(0, trackers);
    if (trackers.version != configVersion || trackers.count > maxTrackers) trackers = {};

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    WiFi.setSleepMode(WIFI_NONE_SLEEP);
    if (!wifi_set_channel(channel) || esp_now_init() != 0 ||
        esp_now_set_self_role(ESP_NOW_ROLE_COMBO) != 0) {
        Serial.println("# ESP-NOW init failed");
        led.displayError(ErrorCodes::ESP_NOW_INIT_FAILED);
    }
    if (esp_now_register_recv_cb(receive) != 0) {
        Serial.println("# ESP-NOW callback failed");
        led.displayError(ErrorCodes::ESP_RECV_CALLACK_REGISTERING_FAILED);
    }
    if (doubleReset) setPairing(true);
    status();
}

void loop() {
    if (armed && millis() >= resetWindowMs) setResetMarker(false);
    if (pairing && millis() - pairingStarted >= pairingWindowMs) setPairing(false);
    led.update();
    switch (Serial.read()) {
    case 'p': setPairing(true); break;
    case 's': setPairing(false); break;
    case '?': status(); break;
    case 'X':
        if (pairing) {
            for (uint8_t i = 0; i < trackers.count; ++i) esp_now_del_peer(trackers.mac[i]);
            trackers = {};
            if (savePairings()) Serial.println("# Pairings cleared");
        }
        break;
    }
    if (tail != head) {
        handle(queue[tail]);
        tail = (tail + 1) % queueSize;
    }
}
