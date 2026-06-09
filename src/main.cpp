#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ArduinoOTA.h>
#include <ESP8266mDNS.h>
#include <WiFiUdp.h>
#include "config.h"
#include "secrets.h"

const uint8_t WOL_MAC_ADDR[] = WOL_MAC;

ESP8266WebServer server(80);
WiFiUDP udp;

const unsigned long HEALTH_INTERVAL_MS = HEALTH_INTERVAL;
const unsigned long HEALTH_CONNECT_TIMEOUT_MS = HEALTH_CONNECT_TIMEOUT;
const unsigned long BLINK_INTERVAL_MS = BLINK_INTERVAL;
const unsigned long PENDING_DURATION_MS = PENDING_DURATION;
const unsigned long DEBOUNCE_DELAY_MS = DEBOUNCE_DELAY;

IPAddress serverIP;

enum PendingAction { NONE, WAKING, SHUTTING_DOWN };
PendingAction pendingAction = NONE;

enum HcState { HC_IDLE, HC_CONNECTING };
HcState hcState = HC_IDLE;
WiFiClient hcClient;
unsigned long hcStartTime = 0;

bool serverHealthy = false;
unsigned long lastHealthCheck = 0;
unsigned long pendingStartTime = 0;
unsigned long lastBlinkToggle = 0;

bool ledState = false;

int lastButtonReading = HIGH;
int buttonState = HIGH;
unsigned long lastDebounceTime = 0;

void ledOn() {
  ledState = true;
  digitalWrite(LED_BUILTIN, LOW);
  Serial.println("LED ON");
}

void ledOff() {
  ledState = false;
  digitalWrite(LED_BUILTIN, HIGH);
  Serial.println("LED OFF");
}

void ledToggle() {
  ledState = !ledState;
  digitalWrite(LED_BUILTIN, ledState ? LOW : HIGH);
}

void startBlinking(PendingAction action) {
  pendingAction = action;
  pendingStartTime = millis();
  lastBlinkToggle = millis();
  ledOn();
  delay(100);
  ledOff();
  Serial.println(action == WAKING ? "Wake sequence started" : "Shutdown sequence started");
}

void sendWOL() {
  uint8_t packet[102];
  memset(packet, 0xFF, 6);
  for (int i = 0; i < 16; i++)
    memcpy(&packet[6 + i * 6], WOL_MAC_ADDR, 6);
  udp.beginPacket(IPAddress(255, 255, 255, 255), 9);
  udp.write(packet, 102);
  udp.endPacket();
  Serial.println("WOL packet sent");
}

void beginHealthCheck(unsigned long now) {
  hcClient = WiFiClient();
  hcClient.setTimeout(10);
  hcClient.connect(serverIP, HEALTH_CHECK_PORT);
  hcState = HC_CONNECTING;
  hcStartTime = now;
}

void processHealthCheck(unsigned long now) {
  if (hcState != HC_CONNECTING) {
    if (now - lastHealthCheck >= HEALTH_INTERVAL_MS) {
      lastHealthCheck = now;
      beginHealthCheck(now);
    }
    return;
  }

  if (hcClient.connected()) {
    hcClient.stop();
    bool wasHealthy = serverHealthy;
    serverHealthy = true;

    if (pendingAction == WAKING && !wasHealthy) {
      pendingAction = NONE;
      ledOn();
      Serial.println("Wake completed");
    } else if (pendingAction == NONE) {
      ledOn();
    }
    Serial.println("Health check -> HEALTHY");
    hcState = HC_IDLE;
  } else if (!hcClient.connected() && (now - hcStartTime >= HEALTH_CONNECT_TIMEOUT_MS || hcClient.status() == CLOSED)) {
    hcClient.stop();
    bool wasHealthy = serverHealthy;
    serverHealthy = false;

    if (pendingAction == SHUTTING_DOWN && wasHealthy) {
      pendingAction = NONE;
      ledOff();
      Serial.println("Shutdown completed");
    } else if (pendingAction == NONE) {
      ledOff();
    }
    Serial.println("Health check -> UNHEALTHY");
    hcState = HC_IDLE;
  }
}

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Server Manager</title>
<style>
body{font-family:sans-serif;text-align:center;padding:2rem}
button{font-size:1.5rem;padding:1rem 2rem;color:#fff;border:none;border-radius:8px;cursor:pointer}
#msg{margin-top:1rem;font-size:1.2rem}
#status{margin-bottom:1rem;font-style:italic;color:#666}
</style>
</head>
<body>
<h1>Server Manager</h1>
<p id="status"></p>
<button id="actionBtn" onclick="doAction()">Wake Server</button>
<p id="msg"></p>
<script>
async function poll(){
  try{
    const r=await fetch('/status');
    const d=await r.json();
    const b=document.getElementById('actionBtn');
    if(d.healthy&&d.action==='none'){
      b.textContent='Shutdown';b.style.background='#f44336';b.dataset.action='shutdown';
    }else{
      b.textContent='Wake Server';b.style.background='#4CAF50';b.dataset.action='wake';
    }
    const s=d.action==='waking'?'Server is waking up...':d.action==='shutting_down'?'Server is shutting down...':'';
    document.getElementById('status').textContent=s;
  }catch(e){}
}
async function doAction(){
  const b=document.getElementById('actionBtn');
  const action=b.dataset.action;
  if(action==='shutdown'&&!confirm('Shut down the server?'))return;
  const r=await fetch('/'+action,{method:'POST'});
  const t=await r.text();
  document.getElementById('msg').textContent=t;
  poll();
}
setInterval(poll,3000);poll();
</script>
</body>
</html>
)rawliteral";

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleStatus() {
  const char* action = pendingAction == WAKING ? "waking" : pendingAction == SHUTTING_DOWN ? "shutting_down" : "none";
  String json = "{\"healthy\":" + String(serverHealthy ? "true" : "false")
              + ",\"action\":\"" + String(action) + "\"}";
  server.send(200, "application/json", json);
}

void doWake() {
  sendWOL();
  startBlinking(WAKING);
}

void doShutdown() {
  WiFiClient c;
  c.setTimeout(5000);
  if (c.connect(serverIP, SHUTDOWN_PORT)) {
    c.print("POST / HTTP/1.1\r\nHost: " + String(SERVER_IP) + "\r\nContent-Length: 0\r\n\r\n");
    while (c.connected() && !c.available()) delay(1);
    int code = 0;
    if (c.available()) {
      String line = c.readStringUntil('\n');
      sscanf(line.c_str(), "HTTP/1.%*d %d", &code);
    }
    c.stop();
    Serial.printf("Shutdown request -> HTTP %d\n", code);
  } else {
    Serial.println("Shutdown request -> connection failed");
  }
  startBlinking(SHUTTING_DOWN);
}

void handleWake() {
  if (pendingAction != NONE) {
    server.send(409, "text/plain", "Action already in progress");
    return;
  }
  doWake();
  server.send(200, "text/plain", "WOL packet sent");
}

void handleShutdown() {
  if (pendingAction != NONE) {
    server.send(409, "text/plain", "Action already in progress");
    return;
  }
  doShutdown();
  server.send(200, "text/plain", "Shutdown request sent");
}

void setup() {
  Serial.begin(9600);
  Serial.println("\n\nBooting...");

  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  Serial.printf("LED_BUILTIN = GPIO%d (active LOW)\n", LED_BUILTIN);
  Serial.printf("BUTTON_PIN = GPIO%d\n", BUTTON_PIN);
  ledOff();

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi connected: " + WiFi.localIP().toString());
  WiFi.hostByName(SERVER_IP, serverIP);
  Serial.printf("Health check target: %s (%d.%d.%d.%d):8006\n", SERVER_IP, serverIP[0], serverIP[1], serverIP[2], serverIP[3]);

  if (MDNS.begin(MDNS_HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    Serial.println("mDNS started: " + String(MDNS_HOSTNAME) + ".local");
  } else {
    Serial.println("mDNS failed to start");
  }
  ArduinoOTA.setHostname(MDNS_HOSTNAME);
  ArduinoOTA.begin();

  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/wake", HTTP_POST, handleWake);
  server.on("/shutdown", HTTP_POST, handleShutdown);
  server.begin();
  Serial.println("HTTP server started");
}

void loop() {
  MDNS.update();
  ArduinoOTA.handle();
  server.handleClient();

  unsigned long now = millis();

  processHealthCheck(now);

  int reading = digitalRead(BUTTON_PIN);
  if (reading != lastButtonReading) {
    lastDebounceTime = now;
    lastButtonReading = reading;
  }

  if (now - lastDebounceTime > DEBOUNCE_DELAY_MS && reading != buttonState) {
    buttonState = reading;
    if (buttonState == LOW && pendingAction == NONE) {
      Serial.print("Button press -> ");
      if (serverHealthy) {
        Serial.println("shutdown");
        doShutdown();
        now = millis();
      } else {
        Serial.println("wake");
        doWake();
        now = millis();
      }
    }
  }

  if (pendingAction != NONE) {
    unsigned long t = millis();
    if (t - pendingStartTime >= PENDING_DURATION_MS) {
      const char* name = pendingAction == WAKING ? "Wake" : "Shutdown";
      pendingAction = NONE;
      ledOff();
      Serial.printf("%s timeout\n", name);
    } else if (t - lastBlinkToggle >= BLINK_INTERVAL_MS) {
      lastBlinkToggle = t;
      ledToggle();
    }
  }
}
