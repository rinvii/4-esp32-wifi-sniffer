# ESP32-C6 WiFi Sniffer

This project implements a "Total Awareness" Wi-Fi monitor on the **ESP32-C6**. It captures raw 802.11 frames in promiscuous mode to track device presence and network activity without connecting to any Access Point.

## What it does
- **Promiscuous Mode:** Sniffs Probe Requests, Beacons, and Deauthentication frames from the air.
- **Channel Hopping:** Cycles through channels 1-13 every 100ms to cover the full 2.4GHz spectrum.
- **Dual Exfiltration:** Prints every packet to Serial and sends prioritized alerts (like Deauth attacks) over Bluetooth LE to a phone.
- **Fingerprinting:** Identifies device vendors (Apple, Microsoft, etc.) using OUI lookups.

## How I work with it
Everything is managed via a `Makefile` for a seamless remote-build workflow:
- `make all`: One command to Sync -> Build -> Pull -> Flash -> Monitor.
- `make menuconfig`: Opens the ESP-IDF configuration on the build server.
- `make lint`: Runs `cppcheck` and `clang-tidy` to keep the code clean.

## The Hardware
- **Board:** ESP32-C6-DevKitC-1.
- **Architecture:** RISC-V.
- **Networking:** Leverages the native C6 Wi-Fi 6 radio for high-sensitivity sniffing.

## Structure
- `src/main.cpp`: The core sniffer logic and frame parsing.
- `platformio.ini`: Uses a `huge_app.csv` partition table to fit the BLE and WiFi stacks.