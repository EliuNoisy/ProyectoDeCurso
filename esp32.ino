#include <WiFi.h>
#include <WebServer.h>
#include <esp_task_wdt.h>
#include <ArduinoJson.h>

// --- 1. CONFIGURACIÓN DE RED ---
const char* ssid = "Mungarro Reyes"; 
const char* password = "1a2b3c4d5e"; 

IPAddress local_IP(192, 168, 100, 32);
IPAddress gateway(192, 168, 100, 1);
IPAddress subnet(255, 255, 255, 0);

WebServer server(80);

// --- 2. VARIABLES DE ESTADO ---
StaticJsonDocument<512> doc;
String jsonEstado = "{\"nivel\":0,\"temp\":0,\"amp_ll\":0,\"fl_ll\":0,\"b_llenado\":false,\"amp_s\":0,\"fl_s\":0,\"b_salida\":false,\"alerta_seco\":false,\"reintento_min\":0}";
unsigned long ultimoMensajeMs = 0;
const unsigned long TIMEOUT_ARDUINO = 6000; 

// --- 3. FRONTEND HTML/JS ---
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="es"><head>
<meta charset="UTF-8"><meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
<title>Tinaco Monitor Pro</title>
<style>
    :root { --bg: #0f172a; --card: #1e293b; --accent: #38bdf8; --text: #f8fafc; --danger: #ef4444; --success: #22c55e; --warn: #f59e0b; }
    body { font-family: -apple-system, system-ui, sans-serif; background: var(--bg); color: var(--text); margin: 0; padding: 15px; display: flex; flex-direction: column; align-items: center; }
    .container { width: 100%; max-width: 450px; display: grid; grid-template-columns: 1fr 1fr; gap: 12px; }
    #offline-overlay { display:none; position:fixed; top:0; left:0; width:100%; height:100%; background:rgba(15,23,42,0.9); z-index:1000; flex-direction:column; align-items:center; justify-content:center; }
    .main-card { grid-column: span 2; background: var(--card); border-radius: 24px; padding: 20px; display: flex; align-items: center; justify-content: space-around; border: 1px solid #334155; }
    .divider { width: 1px; height: 50px; background: #334155; }
    .tinaco-visual { width: 60px; height: 85px; border: 3px solid #64748b; border-radius: 6px 6px 15px 15px; position: relative; overflow: hidden; background: #000; }
    .water { position: absolute; bottom: 0; width: 100%; background: linear-gradient(180deg, var(--accent) 0%, #0369a1 100%); transition: height 1s ease-in-out; }
    .alert-banner { grid-column: span 2; background: #450a0a; border: 2px solid var(--danger); padding: 12px; border-radius: 15px; display: none; text-align: center; animation: pulse 2s infinite; }
    .stat-card { background: var(--card); border-radius: 18px; padding: 15px; border: 1px solid #334155; }
    .label { font-size: 0.65rem; font-weight: 700; text-transform: uppercase; color: #94a3b8; margin-bottom: 5px; }
    .big-val { font-size: 2.2rem; font-weight: 800; }
    .unit { font-size: 0.75rem; color: #94a3b8; }
    .status { display: flex; align-items: center; gap: 6px; margin-top: 8px; font-size: 0.75rem; font-weight: 700; }
    .dot { width: 8px; height: 8px; border-radius: 50%; background: #334155; }
    .dot.on { background: var(--success); box-shadow: 0 0 8px var(--success); }
    .dot.off { background: var(--danger); }
    .wifi-container { display: flex; align-items: flex-end; gap: 3px; height: 18px; }
    .bar { width: 3px; border-radius: 1px; background: #334155; }
    .active { background: var(--success); }
    @keyframes pulse { 0%, 100% { opacity: 1; } 50% { opacity: 0.6; } }
</style></head>
<body>
    <div id="offline-overlay"><h1 style="color:var(--danger); font-size:3rem; margin:0;">⚠️</h1><h2 style="color:white;">ARDUINO OFFLINE</h2></div>
    <div style="width:100%; max-width:450px; margin-bottom:15px; display:flex; justify-content:space-between; align-items:center;">
        <div><h2 style="margin:0; color:var(--accent);">Tinaco Pro</h2><p style="margin:0; font-size:0.7rem; opacity:0.5;" id="last-update">---</p></div>
        <div style="text-align:right;">
            <div class="wifi-container" id="wifi-bars"><div class="bar" style="height:25%"></div><div class="bar" style="height:50%"></div><div class="bar" style="height:75%"></div><div class="bar" style="height:100%"></div></div>
            <span id="rssi-val" style="font-size:0.6rem; opacity:0.6;">-- dBm</span>
        </div>
    </div>
    <div class="container">
        <div id="dry-alert" class="alert-banner"><h3 style="margin:0; color:white; font-size:0.9rem;">⚠️ PROTECCIÓN MARCHA EN SECO</h3><p style="margin:5px 0 0; font-size:1.1rem; font-weight:700;">Reintento: <span id="wait-time">00:00</span></p></div>
        <div class="main-card">
            <div style="text-align:center;"><div class="label">Nivel</div><span class="big-val" id="lvl-txt">0%</span></div>
            <div class="tinaco-visual"><div id="w-level" class="water"></div></div>
            <div class="divider"></div>
            <div style="text-align:center;"><div class="label">Temp</div><span class="big-val"><span id="temp">0.0</span><span class="unit" style="font-size:1rem;">°C</span></span></div>
        </div>
        <div class="stat-card">
            <div class="label">📥 Entrada</div>
            <div style="font-size:1.1rem; font-weight:700;" id="fl_ll">0 <span class="unit">L/m</span></div>
            <div id="amp_ll" style="color:var(--accent); font-size:0.85rem;">0.00 A</div>
            <div class="status"><div id="dot-ll" class="dot"></div> <span id="txt-ll">--</span></div>
        </div>
        <div class="stat-card">
            <div class="label">📤 Salida</div>
            <div style="font-size:1.1rem; font-weight:700;" id="fl_s">0 <span class="unit">L/m</span></div>
            <div id="amp_s" style="color:var(--accent); font-size:0.85rem;">0.00 A</div>
            <div class="status"><div id="dot-s" class="dot"></div> <span id="txt-s">--</span></div>
        </div>
    </div>
    <script>
        // FUNCIÓN REFORZADA DE TIEMPO
        function formatTime(val) {
            let decimalMin = parseFloat(val);
            if (isNaN(decimalMin) || decimalMin <= 0) return "00:00";
            
            let totalSeconds = Math.round(decimalMin * 60);
            let mins = Math.floor(totalSeconds / 60);
            let secs = totalSeconds % 60;
            
            return (mins < 10 ? "0" : "") + mins + ":" + (secs < 10 ? "0" : "") + secs;
        }

        function updateWiFi(rssi) {
            const bars = document.getElementById('wifi-bars').children;
            document.getElementById('rssi-val').innerText = rssi + " dBm";
            for(let i=0; i<4; i++) bars[i].classList.remove('active');
            if(rssi > -90) bars[0].classList.add('active');
            if(rssi > -80) bars[1].classList.add('active');
            if(rssi > -70) bars[2].classList.add('active');
            if(rssi > -60) bars[3].classList.add('active');
        }

        function update() {
            fetch('/data').then(res => res.json()).then(data => {
                document.getElementById('offline-overlay').style.display = data.online ? "none" : "flex";
                document.getElementById('w-level').style.height = data.nivel + "%";
                document.getElementById('lvl-txt').innerText = data.nivel + "%";
                document.getElementById('temp').innerText = data.temp.toFixed(1);
                document.getElementById('fl_ll').innerHTML = data.fl_ll.toFixed(1) + ' <span class="unit">L/m</span>';
                document.getElementById('amp_ll').innerText = data.amp_ll.toFixed(2) + ' A';
                document.getElementById('dot-ll').className = data.b_llenado ? "dot on" : "dot off";
                document.getElementById('txt-ll').innerText = data.b_llenado ? "LLENANDO" : "STANDBY";
                document.getElementById('fl_s').innerHTML = data.fl_s.toFixed(1) + ' <span class="unit">L/m</span>';
                document.getElementById('amp_s').innerText = data.amp_s.toFixed(2) + ' A';
                document.getElementById('dot-s').className = data.b_salida ? "dot on" : "dot off";
                document.getElementById('txt-s').innerText = data.b_salida ? "FLUJO OK" : "SIN FLUJO";
                
                const alertBox = document.getElementById('dry-alert');
                const timeSpan = document.getElementById('wait-time');
                
                if(data.alerta_seco && data.online) {
                    alertBox.style.display = 'block';
                    timeSpan.innerText = formatTime(data.reintento_min);
                } else { 
                    alertBox.style.display = 'none'; 
                }

                updateWiFi(data.rssi);
                document.getElementById('last-update').innerText = "Sinc: " + new Date().toLocaleTimeString();
            }).catch(e => { console.error(e); });
        }
        setInterval(update, 2000); update();
    </script>
</body></html>
)rawliteral";

// --- 4. LÓGICA ESP32 ---
void setup() {
  Serial.begin(9600);
  WiFi.begin(ssid, password);
  WiFi.config(local_IP, gateway, subnet);
  while (WiFi.status() != WL_CONNECTED) { delay(500); }
  server.on("/", []() { server.send(200, "text/html", index_html); });
  server.on("/data", HTTP_GET, []() {
    StaticJsonDocument<512> tempDoc;
    bool vivo = (millis() - ultimoMensajeMs < TIMEOUT_ARDUINO);
    if (vivo) deserializeJson(tempDoc, jsonEstado);
    else { tempDoc["nivel"] = 0; tempDoc["temp"] = 0; }
    tempDoc["online"] = vivo;
    tempDoc["rssi"] = WiFi.RSSI();
    String output; serializeJson(tempDoc, output);
    server.send(200, "application/json", output);
  });
  server.begin();
  esp_task_wdt_config_t wdt_config = { .timeout_ms = 15000, .idle_core_mask = 1, .trigger_panic = true };
  esp_task_wdt_init(&wdt_config);
  esp_task_wdt_add(NULL);
}

void loop() {
  server.handleClient();
  esp_task_wdt_reset();

  if (Serial.available() > 0) {
    if (Serial.peek() == '{') {
      DeserializationError error = deserializeJson(doc, Serial);
      if (!error) { 
        serializeJson(doc, jsonEstado); 
        ultimoMensajeMs = millis();
        Serial.print("[DATA]: "); serializeJson(doc, Serial); Serial.println(); 
      }
    } else { Serial.read(); }
  }
}