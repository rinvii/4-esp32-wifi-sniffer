#include "esp_wifi.h"
#include <Arduino.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <WiFi.h>

// Config
#define CHANNEL_HOP_SPEED 100
#define SERIAL_BAUD 115200
#define QUEUE_SIZE 128

// BLE
#define SERVICE_UUID "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define CHARACTERISTIC_UUID "beb5483e-36e1-4688-b7f5-ea07361b26a8"

// Bitmasks
#define FRAME_TYPE_MGMT 0x00
#define FRAME_TYPE_CTRL 0x01
#define FRAME_TYPE_DATA 0x02

#define SUBTYPE_PROBE_REQ 0x04
#define SUBTYPE_BEACON 0x08
#define SUBTYPE_DEAUTH 0x0C

// Globals
BLEServer *pServer = NULL;
BLECharacteristic *pCharacteristic = NULL;
bool deviceConnected = false;
bool oldDeviceConnected = false;
QueueHandle_t packetQueue;

// Types
struct SniffedPacket {
  uint8_t type;      // 0=Probe, 1=Deauth, 2=Data, 3=Beacon
  uint8_t mac[6];
  uint8_t target[6];
  int8_t rssi;
  int len;
  char ssid[33];
  bool is_microsoft;
  bool is_apple;
  bool is_wifi6;
};

// Header
struct FullHeader {
  uint16_t frame_control;
  uint16_t duration;
  uint8_t addr1[6];
  uint8_t addr2[6];
  uint8_t addr3[6];
  uint16_t seq_ctrl;
};

// BLE Callbacks
class MyServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *pServer) {
    deviceConnected = true;
    Serial.println("BLE Connected");
  };
  void onDisconnect(BLEServer *pServer) {
    deviceConnected = false;
    Serial.println("BLE Disconnected");
  }
};

// Helpers
void formatMac(uint8_t *mac, char *buffer) {
  sprintf(buffer, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2],
          mac[3], mac[4], mac[5]);
}

void parsePayload(SniffedPacket *qData, uint8_t *payload, int len) {
  int offset = 0;
  while (offset < len) {
    if (offset + 1 >= len)
      break;
    uint8_t tag_id = payload[offset];
    uint8_t tag_len = payload[offset + 1];
    if (offset + 2 + tag_len > len)
      break;
    uint8_t *tag_data = &payload[offset + 2];

    // SSID
    if (tag_id == 0 && tag_len > 0 && tag_len < 32) {
      memcpy(qData->ssid, tag_data, tag_len);
      qData->ssid[tag_len] = '\0';
    }
    // Vendors
    if (tag_id == 221 && tag_len >= 3) {
      if (tag_data[0] == 0x00 && tag_data[1] == 0x50 && tag_data[2] == 0xF2)
        qData->is_microsoft = true;
      else if (tag_data[0] == 0x00 && tag_data[1] == 0x17 &&
               tag_data[2] == 0xF2)
        qData->is_apple = true;
    }
    // WiFi 6
    if (tag_id == 255 && tag_len > 0 && tag_data[0] == 35)
      qData->is_wifi6 = true;

    offset += 2 + tag_len;
  }
}

// Sniffer
void sniffer_callback(void *buf, wifi_promiscuous_pkt_type_t type) {
  wifi_promiscuous_pkt_t *packet = (wifi_promiscuous_pkt_t *)buf;
  FullHeader *header = (FullHeader *)packet->payload;
  int len = packet->rx_ctrl.sig_len;

  uint8_t f_type = (header->frame_control & 0b00001100) >> 2;
  uint8_t f_subtype = (header->frame_control & 0b11110000) >> 4;

  SniffedPacket qData;
  memset(&qData, 0, sizeof(SniffedPacket));
  qData.rssi = packet->rx_ctrl.rssi;
  qData.len = len;

  // Management
  if (f_type == FRAME_TYPE_MGMT) {

    // Probe
    if (f_subtype == SUBTYPE_PROBE_REQ) {
      qData.type = 0;
      memcpy(qData.mac, header->addr2, 6);
      parsePayload(&qData, packet->payload + sizeof(FullHeader),
                   len - sizeof(FullHeader));
      xQueueSendFromISR(packetQueue, &qData, NULL);
    }

    // Beacon
    else if (f_subtype == SUBTYPE_BEACON) {
      if (packet->rx_ctrl.rssi > -75) {
        qData.type = 3;
        memcpy(qData.mac, header->addr2, 6);
        parsePayload(&qData, packet->payload + sizeof(FullHeader),
                     len - sizeof(FullHeader));
        xQueueSendFromISR(packetQueue, &qData, NULL);
      }
    }

    // Deauth
    else if (f_subtype == SUBTYPE_DEAUTH) {
      qData.type = 1;
      memcpy(qData.mac, header->addr2, 6);
      memcpy(qData.target, header->addr1, 6);
      xQueueSendFromISR(packetQueue, &qData, NULL);
    }
  }

  // Data
  else if (f_type == FRAME_TYPE_DATA && len > 34) {
    qData.type = 2;
    memcpy(qData.mac, header->addr2, 6);
    memcpy(qData.target, header->addr1, 6);
    xQueueSendFromISR(packetQueue, &qData, NULL);
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD);

  // Safe wait
  unsigned long startWait = millis();
  while (!Serial && (millis() - startWait < 3000)) {
    delay(10);
  }

  Serial.println("SNIFFER ACTIVE");

  packetQueue = xQueueCreate(QUEUE_SIZE, sizeof(SniffedPacket));

  // BLE
  BLEDevice::init("ESP32");
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  BLEService *pService = pServer->createService(SERVICE_UUID);
  pCharacteristic = pService->createCharacteristic(
      CHARACTERISTIC_UUID,
      BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  pCharacteristic->addDescriptor(new BLE2902());
  pService->start();

  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(SERVICE_UUID);
  pAdvertising->setScanResponse(false);
  pAdvertising->setMinPreferred(0x0);
  BLEDevice::startAdvertising();

  // WiFi
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_promiscuous_rx_cb(&sniffer_callback);
}

// Main Loop
unsigned long lastHopTime = 0;
int currentChannel = 1;
char bleBuffer[128];
char macStr[18];
char targetStr[18];

void loop() {
  // BLE Reconnect
  if (!deviceConnected && oldDeviceConnected) {
    delay(500);
    pServer->startAdvertising();
    oldDeviceConnected = deviceConnected;
  }
  if (deviceConnected && !oldDeviceConnected) {
    oldDeviceConnected = deviceConnected;
  }

  // Queue
  SniffedPacket packet;
  while (xQueueReceive(packetQueue, &packet, 0) == pdTRUE) {

    memset(bleBuffer, 0, sizeof(bleBuffer));
    formatMac(packet.mac, macStr);

    if (packet.type == 0) { // Probe
      snprintf(bleBuffer, 127, "PROBE: %s [%d] %s", macStr, packet.rssi,
               (strlen(packet.ssid) > 0 ? packet.ssid : "<HIDDEN>"));
    } else if (packet.type == 3) { // Beacon
      snprintf(bleBuffer, 127, "ROUTER: %s [%d] %s", macStr, packet.rssi,
               (strlen(packet.ssid) > 0 ? packet.ssid : "<HIDDEN>"));
    } else if (packet.type == 1) { // Deauth
      formatMac(packet.target, targetStr);
      snprintf(bleBuffer, 127, "ALARM: %s -> %s", macStr, targetStr);
    } else if (packet.type == 2) { // Data
      snprintf(bleBuffer, 127, "DATA: %s (%d bytes) [%d]", macStr, packet.len,
               packet.rssi);
    }

    // Log Serial
    Serial.println(bleBuffer);

    // Send BLE
    if (deviceConnected) {
      bool sendToPhone = false;

      if (packet.type == 0 || packet.type == 1)
        sendToPhone = true;
      if (packet.type == 3 && packet.rssi > -60)
        sendToPhone = true;
      if (packet.type == 2 && packet.rssi > -50)
        sendToPhone = true;

      if (sendToPhone) {
        pCharacteristic->setValue((uint8_t *)bleBuffer, strlen(bleBuffer));
        pCharacteristic->notify();
        delay(5);
      }
    }
  }

  // Hop
  unsigned long currentTime = millis();
  if (currentTime - lastHopTime >= CHANNEL_HOP_SPEED) {
    lastHopTime = currentTime;
    currentChannel++;
    if (currentChannel > 13)
      currentChannel = 1;
    esp_wifi_set_channel(currentChannel, WIFI_SECOND_CHAN_NONE);
  }
}