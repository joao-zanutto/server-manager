# Server Manager

ESP8266-based (NodeMCU v3) remote power manager with Wake-on-LAN and shutdown capabilities.

## Features

- **Wake-on-LAN** — sends magic packet to wake a server
- **Shutdown** — triggers server shutdown via HTTP (port 8007)
- **Health check** — polls server at port 8006 every 10s, reflects status via onboard LED
- **Visual feedback** — LED blinks during wake/shutdown sequences, steady ON when healthy
- **Physical button** — KY-004 on D2 to toggle wake/shutdown
- **Web UI** — served on port 80 with dynamic button (green = wake, red = shutdown)
- **OTA updates** — wireless firmware upload via `pio run --target upload`
- **mDNS** — accessible as `http://server-manager.local/`

## Wiring

| KY-004 | NodeMCU |
|---|---|
| S | D2 (GPIO4) |
| VCC | 3.3V |
| GND | GND |

## Configuration

**`include/secrets.h`** — sensitive, not committed to git:
```cpp
#define WIFI_SSID "your_wifi"
#define WIFI_PASSWORD "your_password"
#define WOL_MAC {0x00, 0x11, 0x22, 0x33, 0x44, 0x55}
#define SERVER_IP "192.168.1.100"
```

**`include/config.h`** — non-sensitive, safe to commit:
```cpp
#define HEALTH_CHECK_EXPECTED_CODE 200
#define MDNS_HOSTNAME "server-manager"
#define BUTTON_PIN 4
#define HEALTH_INTERVAL 10000        // ms between health checks
#define BLINK_INTERVAL 500           // ms per blink half-cycle
#define PENDING_DURATION 90000       // ms blink timeout
```

## Shutdown service (port 8007)

Lives in `server-shutdown/`. A tiny Python HTTP server that runs `systemctl poweroff` on POST.

```bash
# Copy to server
sudo cp server-shutdown/shutdown-server.py /usr/local/bin/
sudo chmod +x /usr/local/bin/shutdown-server.py

# Install systemd service
sudo cp server-shutdown/shutdown-server.service /etc/systemd/system/
sudo systemctl enable --now shutdown-server
```

## Health check (port 8006)

Must return `HEALTH_CHECK_EXPECTED_CODE` (e.g. 200) when the server is running. Can be any service — a web server, API, or a simple static page.
