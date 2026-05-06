#include <Arduino.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "freertos/timers.h"
#include "WiFi.h"
#include "WebServer.h"
#include "secrets.h"

// replace these two lines:
const char* wifiSsid     = WIFI_SSID;
const char* wifiPassword = WIFI_PASS;

#if CONFIG_FREERTOS_UNICORE
static const BaseType_t app_cpu = 0;
#else
static const BaseType_t app_cpu = 1;
#endif

#define CO2_BIT  (1 << 0)
#define TEMP_BIT (1 << 1)

#define LOG_INFO     0
#define LOG_WARN     1
#define LOG_ERROR    2
#define LOG_CRITICAL 3

void logEvent(int level, const char* source, const char* message);

EventGroupHandle_t myEventGroup;
QueueHandle_t      tempQueue, humidQueue, airQueue;
SemaphoreHandle_t  serialMutex;

volatile int  latestTemp  = 0;
volatile int  latestHumid = 0;
volatile int  latestAir   = 0;

TimerHandle_t autoSilenceTimer;
TimerHandle_t autoRearmTimer;

bool systemArmed    = true;
const int led       = 2;
bool alarmWasActive = false;

WebServer server(80);


// ─────────────────────────────────────────────────────────────
//  Embedded HTML dashboard
// ─────────────────────────────────────────────────────────────
const char DASHBOARD_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8"/>
<meta name="viewport" content="width=device-width, initial-scale=1.0"/>
<title>ARIA — Office Monitor</title>
<style>
  :root {
    --bg1:#1b1421; --bg2:#251b2f; --rose:#d46a8b; --rose2:#efb3c6;
    --sage:#7eab98; --gold:#d2b06e; --text:#f5eef7; --muted:#b7adbf;
    --card:rgba(255,255,255,.07); --line:rgba(255,255,255,.12);
  }
  *{box-sizing:border-box} body{margin:0;min-height:100vh;font-family:system-ui,-apple-system,'Segoe UI',sans-serif;color:var(--text);background:radial-gradient(circle at top left,#3d2443 0%,transparent 35%),linear-gradient(135deg,var(--bg1),var(--bg2));}
  body::before{content:'';position:fixed;inset:0;background:radial-gradient(circle at 20% 20%,rgba(212,106,139,.16),transparent 25%),radial-gradient(circle at 80% 10%,rgba(126,171,152,.12),transparent 20%),radial-gradient(circle at 70% 80%,rgba(210,176,110,.10),transparent 24%);pointer-events:none}
  .wrap{max-width:980px;margin:0 auto;padding:24px}
  .top{display:flex;justify-content:space-between;align-items:flex-end;gap:16px;border-bottom:1px solid var(--line);padding:8px 0 18px;margin-bottom:18px}
  h1{margin:0;font-size:clamp(28px,4vw,42px);font-weight:700;letter-spacing:-.04em}
  .sub{margin-top:4px;color:var(--muted);font-size:12px;letter-spacing:.18em;text-transform:uppercase}
  .pill{display:inline-flex;align-items:center;gap:8px;padding:8px 12px;border-radius:999px;background:var(--card);border:1px solid var(--line);font-size:12px;letter-spacing:.12em;text-transform:uppercase}
  .dot{width:8px;height:8px;border-radius:50%;background:var(--sage);box-shadow:0 0 10px rgba(126,171,152,.7);animation:blink 1.4s infinite}
  @keyframes blink{50%{opacity:.35}}
  .banner{display:none;margin:18px 0;padding:14px 16px;border-radius:16px;background:rgba(212,106,139,.10);border:1px solid rgba(212,106,139,.35)}
  .banner.on{display:block}
  .grid{display:grid;grid-template-columns:repeat(3,1fr);gap:14px}
  .card{background:var(--card);border:1px solid var(--line);border-radius:20px;padding:18px;backdrop-filter:blur(10px);box-shadow:0 20px 40px rgba(0,0,0,.18)}
  .label{color:var(--muted);font-size:11px;letter-spacing:.18em;text-transform:uppercase}
  .value{font-size:44px;font-weight:700;line-height:1;margin-top:10px}
  .unit{font-size:16px;color:var(--muted);font-weight:500;margin-left:4px}
  .bar{height:4px;border-radius:999px;background:rgba(255,255,255,.08);overflow:hidden;margin-top:14px}
  .bar > span{display:block;height:100%;border-radius:inherit;background:linear-gradient(90deg,var(--rose),var(--rose2));width:0%}
  .controls{display:flex;gap:12px;flex-wrap:wrap;margin:18px 0}
  button{border:1px solid var(--line);background:rgba(255,255,255,.05);color:var(--text);padding:12px 18px;border-radius:12px;font-weight:600;cursor:pointer}
  button:hover{transform:translateY(-1px)}
  .log{margin-top:18px;border:1px solid var(--line);border-radius:18px;overflow:hidden;background:var(--card)}
  .log-h{display:flex;justify-content:space-between;padding:14px 16px;border-bottom:1px solid var(--line);font-size:12px;letter-spacing:.16em;text-transform:uppercase;color:var(--muted)}
  .row{display:grid;grid-template-columns:72px 66px 72px 1fr;gap:10px;padding:10px 16px;border-bottom:1px solid rgba(255,255,255,.06);font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:11px}
  .lvl-info{color:var(--sage)} .lvl-warn{color:var(--gold)} .lvl-critical{color:var(--rose2)}
  .footer{display:flex;justify-content:space-between;gap:12px;flex-wrap:wrap;margin-top:16px;color:var(--muted);font-size:11px;letter-spacing:.14em;text-transform:uppercase}
  @media (max-width:760px){.grid{grid-template-columns:1fr}.row{grid-template-columns:66px 1fr;}.row span:nth-child(2),.row span:nth-child(3){display:none}.top{align-items:flex-start;flex-direction:column}}
</style>
</head>
<body>
<div class="wrap">
  <div class="top">
    <div>
      <h1>ARIA</h1>
      <div class="sub">Ambient room intelligence assistant</div>
    </div>
    <div class="pill"><span class="dot"></span><span id="armedText">Live</span> · <span id="clock">--:--:--</span></div>
  </div>

  <div id="banner" class="banner">Critical conditions detected: temperature and CO₂ are both above threshold.</div>

  <div class="grid">
    <div class="card"><div class="label">Temperature</div><div class="value" id="tempVal">--<span class="unit">°C</span></div><div class="bar"><span id="tempBar"></span></div></div>
    <div class="card"><div class="label">Humidity</div><div class="value" id="humidVal">--<span class="unit">%</span></div><div class="bar"><span id="humidBar"></span></div></div>
    <div class="card"><div class="label">Air Quality</div><div class="value" id="airVal">--<span class="unit">ppm</span></div><div class="bar"><span id="airBar"></span></div></div>
  </div>

  <div class="controls">
    <button onclick="sendCmd('SILENCE')">Silence</button>
    <button onclick="sendCmd('RESUME')">Resume</button>
  </div>

  <div class="log">
    <div class="log-h"><span>Activity</span><span id="count">0 events</span></div>
    <div id="feed"></div>
  </div>

  <div class="footer"><span>Built by Rolake</span><span id="state">ARMED</span></div>
</div>

<script>
const feed = document.getElementById('feed');
const logs = [];
let prevArmed = null;
function addLog(level, src, msg) {
  const ts = new Date().toLocaleTimeString('en-GB',{hour12:false});
  logs.unshift({ts,level,src,msg});
  if (logs.length > 50) logs.pop();
  feed.innerHTML = logs.map(e => `<div class="row"><span>${e.ts}</span><span class="lvl-${e.level.toLowerCase()}">${e.level}</span><span>[${e.src}]</span><span>${e.msg}</span></div>`).join('');
  document.getElementById('count').textContent = `${logs.length} events`;
}
function tick(){document.getElementById('clock').textContent = new Date().toLocaleTimeString('en-GB',{hour12:false});}
setInterval(tick,1000); tick();
function updateBar(id, value, max){ document.getElementById(id).style.width = Math.max(0, Math.min(100, value/max*100)) + '%'; }
async function fetchData(){
  const r = await fetch('/data'); if(!r.ok) return;
  const d = await r.json();
  document.getElementById('tempVal').innerHTML  = `${d.temp}<span class="unit">°C</span>`;
  document.getElementById('humidVal').innerHTML = `${d.humid}<span class="unit">%</span>`;
  document.getElementById('airVal').innerHTML   = `${d.air}<span class="unit">ppm</span>`;
  updateBar('tempBar', d.temp, 45);
  updateBar('humidBar', d.humid, 100);
  updateBar('airBar', d.air, 2000);
  const armed = d.armed;
  document.getElementById('state').textContent = armed ? 'ARMED' : 'SILENCED';
  document.getElementById('armedText').textContent = armed ? 'Online' : 'Muted';
  document.getElementById('banner').classList.toggle('on', armed && d.temp > 26 && d.air > 1500);
  if (prevArmed !== null && prevArmed !== armed) addLog(armed ? 'INFO' : 'WARN', 'SYS', armed ? 'System re-armed.' : 'System silenced.');
  if (armed && d.temp > 26 && d.air > 1500) addLog('CRITICAL', 'ALARM', `Temp ${d.temp}°C | CO₂ ${d.air} ppm`);
  prevArmed = armed;
}
function sendCmd(cmd){ fetch('/cmd?c=' + cmd).then(() => { addLog(cmd==='SILENCE'?'WARN':'INFO', 'CTRL', cmd + ' command sent.'); setTimeout(fetchData, 300); }); }
addLog('INFO','SYS','Dashboard ready.');
fetchData(); setInterval(fetchData, 2000);
</script>
</body>
</html>
)rawliteral";


// ─────────────────────────────────────────────────────────────
//  WiFi task — serves the dashboard + JSON API + command endpoint
// ─────────────────────────────────────────────────────────────
void wifiTask(void *parameter) {

  // ── main dashboard page ──────────────────────────────────
  server.on("/", []() {
    server.send_P(200, "text/html", DASHBOARD_HTML);
  });

  // ── JSON data endpoint (polled every 2 s by the dashboard) ──
  server.on("/data", []() {
    bool armed = false;
    int temp = 0, humid = 0, air = 0;
    if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
      armed = systemArmed;
      temp  = latestTemp;
      humid = latestHumid;
      air   = latestAir;
      xSemaphoreGive(serialMutex);
    }
    char json[128];
    snprintf(json, sizeof(json),
      "{\"armed\":%s,\"temp\":%d,\"humid\":%d,\"air\":%d}",
      armed ? "true" : "false", temp, humid, air);
    server.send(200, "application/json", json);
  });

  // ── command endpoint ─────────────────────────────────────
  server.on("/cmd", []() {
    if (server.hasArg("c")) {
      String cmd = server.arg("c");
      bool ledOff = false;
      if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (cmd == "SILENCE") {
          systemArmed    = false;
          alarmWasActive = false;
          ledOff         = true;
          logEvent(LOG_WARN, "WEB", "System SILENCED via dashboard.");
        } else if (cmd == "RESUME") {
          systemArmed = true;
          logEvent(LOG_INFO, "WEB", "System RE-ARMED via dashboard.");
        }
        xSemaphoreGive(serialMutex);
      }
      if (ledOff) digitalWrite(led, LOW);
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(wifiSsid, wifiPassword);

  bool         serverStarted = false;
  unsigned long connectStart = millis();
  unsigned long lastIpLog    = 0;

  while (1) {
    if (WiFi.status() == WL_CONNECTED) {
      if (!serverStarted) {
        char ipBuf[48];
        snprintf(ipBuf, sizeof(ipBuf), "Connected! IP: %s", WiFi.localIP().toString().c_str());
        logEvent(LOG_INFO, "WIFI", ipBuf);
        server.begin();
        serverStarted = true;
      }
      if (millis() - lastIpLog > 30000) {
        char ipBuf2[48];
        snprintf(ipBuf2, sizeof(ipBuf2), "IP: %s", WiFi.localIP().toString().c_str());
        logEvent(LOG_INFO, "WIFI", ipBuf2);
        lastIpLog = millis();
      }
      server.handleClient();
    } else if (serverStarted) {
      serverStarted = false;
      logEvent(LOG_WARN, "WIFI", "WiFi disconnected. Retrying.");
      WiFi.disconnect();
      WiFi.begin(wifiSsid, wifiPassword);
      connectStart = millis();
    } else if (millis() - connectStart > 15000) {
      logEvent(LOG_WARN, "WIFI", "WiFi timeout. Retrying.");
      WiFi.disconnect();
      WiFi.begin(wifiSsid, wifiPassword);
      connectStart = millis();
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

// ─────────────────────────────────────────────────────────────
//  Timer callbacks
// ─────────────────────────────────────────────────────────────
void autoSilenceCallback(TimerHandle_t xTimer) {
  if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    systemArmed = false;
    digitalWrite(led, LOW);
    xSemaphoreGive(serialMutex);
  }
  logEvent(LOG_WARN, "TIMER", "AUTO-SILENCE: Alarm active 30 s. Disarming.");
  if (xTimerIsTimerActive(autoRearmTimer) == pdFALSE) xTimerStart(autoRearmTimer, 0);
}

void autoRearmCallback(TimerHandle_t xTimer) {
  if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    systemArmed    = true;
    alarmWasActive = false;
    xSemaphoreGive(serialMutex);
  }
  logEvent(LOG_INFO, "TIMER", "AUTO-REARM: 60 s elapsed. System ARMED.");
}

// ─────────────────────────────────────────────────────────────
//  Sensor tasks (unchanged logic)
// ─────────────────────────────────────────────────────────────
void getHumidity(void *parameter) {
  while (1) {
    int humid = random(30, 90);
    if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(10)) == pdTRUE) { latestHumid = humid; xSemaphoreGive(serialMutex); }
    xQueueSend(humidQueue, &humid, portMAX_DELAY);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

void getTemp(void *parameter) {
  while (1) {
    int temp = random(25, 40);
    if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(10)) == pdTRUE) { latestTemp = temp; xSemaphoreGive(serialMutex); }
    xQueueSend(tempQueue, &temp, portMAX_DELAY);
    if (temp > 26) xEventGroupSetBits(myEventGroup, TEMP_BIT);
    else           xEventGroupClearBits(myEventGroup, TEMP_BIT);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

void getair(void *parameter) {
  while (1) {
    int air = random(1200, 2000);
    if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(10)) == pdTRUE) { latestAir = air; xSemaphoreGive(serialMutex); }
    xQueueSend(airQueue, &air, portMAX_DELAY);
    if (air > 1500) xEventGroupSetBits(myEventGroup, CO2_BIT);
    else            xEventGroupClearBits(myEventGroup, CO2_BIT);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// ─────────────────────────────────────────────────────────────
//  Logging utility
// ─────────────────────────────────────────────────────────────
const char* logLevelNames[] = {"[INFO]","[WARN]","[ERROR]","[CRITICAL]"};
void logEvent(int level, const char* source, const char* message) {
  if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    unsigned long ms = millis();
    unsigned int m = (ms/1000)/60, s = (ms/1000)%60;
    Serial.printf("%02d:%02d %s [%s] %s\n", m, s, logLevelNames[level], source, message);
    xSemaphoreGive(serialMutex);
  }
}

// ─────────────────────────────────────────────────────────────
//  Display task
// ─────────────────────────────────────────────────────────────
void displayTask(void *parameter) {
  int temp=0, humid=0, air=0;
  while (1) {
    xQueueReceive(tempQueue,  &temp,  pdMS_TO_TICKS(100));
    xQueueReceive(humidQueue, &humid, pdMS_TO_TICKS(100));
    xQueueReceive(airQueue,   &air,   pdMS_TO_TICKS(100));
    char buf[256];
    snprintf(buf, sizeof(buf),
      "\n=== Office Status ===\nState: %s\nTemp: %d C | Humid: %d %% | Air: %d ppm",
      systemArmed ? "ARMED" : "SILENCED", temp, humid, air);
    logEvent(LOG_INFO, "DISPLAY", buf);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// ─────────────────────────────────────────────────────────────
//  Alarm task
// ─────────────────────────────────────────────────────────────
void alarmTask(void *parameter) {
  while (1) {
    EventBits_t bits = xEventGroupWaitBits(myEventGroup, CO2_BIT|TEMP_BIT, pdFALSE, pdTRUE, pdMS_TO_TICKS(200));
    bool conditionsMet = ((bits & (CO2_BIT|TEMP_BIT)) == (CO2_BIT|TEMP_BIT));
    bool armedSnapshot = false;
    if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(20)) == pdTRUE) { armedSnapshot = systemArmed; xSemaphoreGive(serialMutex); }

    if (conditionsMet && armedSnapshot && !alarmWasActive) {
      int sT=0, sH=0, sA=0;
      if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        alarmWasActive = true; sT = latestTemp; sH = latestHumid; sA = latestAir;
        xSemaphoreGive(serialMutex);
      }
      char buf[128];
      snprintf(buf, sizeof(buf), "CRITICAL: Temp %d C | Humid %d %% | Air %d ppm", sT, sH, sA);
      logEvent(LOG_CRITICAL, "ALARM", buf);
      if (xTimerIsTimerActive(autoSilenceTimer) == pdFALSE) xTimerStart(autoSilenceTimer, 0);
      digitalWrite(led, HIGH); vTaskDelay(pdMS_TO_TICKS(1000));
      digitalWrite(led, LOW);  vTaskDelay(pdMS_TO_TICKS(1000));
    } else {
      if (!conditionsMet || !armedSnapshot) {
        if (xSemaphoreTake(serialMutex, pdMS_TO_TICKS(20)) == pdTRUE) { alarmWasActive = false; xSemaphoreGive(serialMutex); }
      }
      vTaskDelay(pdMS_TO_TICKS(500));
    }
  }
}

// ─────────────────────────────────────────────────────────────
//  Serial control task
// ─────────────────────────────────────────────────────────────
void alarmControl(void *parameter) {
  while (1) {
    if (Serial.available() > 0) {
      String command = Serial.readStringUntil('\n');
      command.trim();
      bool ledOff = false; int lvl = LOG_INFO; const char* msg = nullptr;
      if (xSemaphoreTake(serialMutex, portMAX_DELAY) == pdTRUE) {
        if (command == "SILENCE") { systemArmed=false; alarmWasActive=false; ledOff=true; lvl=LOG_WARN; msg="System DISARMED via serial."; }
        else if (command == "RESUME") { systemArmed=true; lvl=LOG_INFO; msg="System ARMED via serial."; }
        else { lvl=LOG_WARN; msg="Unknown command. Use SILENCE or RESUME."; }
        xSemaphoreGive(serialMutex);
      }
      if (ledOff) digitalWrite(led, LOW);
      if (msg) logEvent(lvl, "CTRL", msg);
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// ─────────────────────────────────────────────────────────────
//  Setup
// ─────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  pinMode(led, OUTPUT);

  serialMutex  = xSemaphoreCreateMutex();
  myEventGroup = xEventGroupCreate();
  tempQueue    = xQueueCreate(5, sizeof(int));
  humidQueue   = xQueueCreate(5, sizeof(int));
  airQueue     = xQueueCreate(5, sizeof(int));

  autoSilenceTimer = xTimerCreate("AutoSilence", pdMS_TO_TICKS(30000), pdFALSE, (void*)0, autoSilenceCallback);
  autoRearmTimer   = xTimerCreate("AutoRearm",   pdMS_TO_TICKS(60000), pdFALSE, (void*)0, autoRearmCallback);

  xTaskCreatePinnedToCore(getHumidity,  "Humid", 2048, NULL, 1, NULL, app_cpu);
  xTaskCreatePinnedToCore(getTemp,      "Temp",  2048, NULL, 1, NULL, app_cpu);
  xTaskCreatePinnedToCore(getair,       "Air",   2048, NULL, 1, NULL, app_cpu);
  xTaskCreatePinnedToCore(displayTask,  "Disp",  2048, NULL, 1, NULL, app_cpu);
  xTaskCreatePinnedToCore(alarmTask,    "Alarm", 2048, NULL, 2, NULL, app_cpu);
  xTaskCreatePinnedToCore(alarmControl, "Ctrl",  2048, NULL, 1, NULL, app_cpu);
  xTaskCreatePinnedToCore(wifiTask,     "WiFi",  8192, NULL, 1, NULL, app_cpu);
}

void loop() {}
