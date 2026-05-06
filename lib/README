# ARIA — Ambient Room Intelligence Assistant

An ESP32-based office environment monitor built with FreeRTOS and a custom web dashboard.

## Features
- Real-time temperature, humidity, and CO₂ monitoring
- FreeRTOS multitasking with queues, semaphores, and event groups
- Auto-silence (30s) and auto-rearm (60s) alarm timers
- Beautiful web dashboard served directly from the ESP32
- Serial and web-based alarm control (SILENCE / RESUME)

## Hardware
- ESP32 / ESP32-S3
- DHT22 or equivalent temp/humidity sensor
- MQ-135 or equivalent CO₂/air quality sensor

## Setup
1. Clone the repo
2. Copy `include/secrets.h.example` to `include/secrets.h` and fill in your WiFi credentials
3. Open in PlatformIO and flash to your ESP32
4. Visit the ESP32's IP address in your browser

## Built with
- PlatformIO + Arduino framework
- FreeRTOS (tasks, queues, semaphores, event groups, software timers)
- Vanilla HTML/CSS/JS dashboard served via ESP32 WebServer