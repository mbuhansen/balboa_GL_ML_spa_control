// bwa-lignende web-UI til styring af spaen.
// Status leveres live over WebSocket (port 81); knapper sender korte tekst-kommandoer
// tilbage, der mappes til de eksisterende COMMAND_* makroer i constants.h.

// Single-page UI gemt i flash. Holdt ASCII-rent: Danske tegn som HTML-entiteter (&aring; ...)
// og JS-strenge som \u-escapes, så filens kildekodning er ligegyldig.
static const char INDEX_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html><html lang="da"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>Spa</title>
<link rel="manifest" href="/manifest.json">
<meta name="theme-color" content="#1b3a57">
<meta name="mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-status-bar-style" content="black-translucent">
<meta name="apple-mobile-web-app-title" content="Spa">
<link rel="apple-touch-icon" href="/icon.svg">
<link rel="icon" href="/icon.svg" type="image/svg+xml">
<style>
:root{--hdr:#1b3a57;--accent:#2d6fb3;--bg:#0e1116;--panel:#dfe3e8;}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;font-family:-apple-system,Segoe UI,Roboto,Arial,sans-serif;background:var(--bg);color:#fff;display:flex;justify-content:center}
.app{width:100%;max-width:430px;min-height:100vh;background:#fff;color:#23303a;display:flex;flex-direction:column}
.hdr{background:var(--hdr);color:#fff;display:flex;align-items:center;justify-content:center;position:relative;height:54px;font-weight:600;letter-spacing:2px}
.hdr .gear{position:absolute;right:16px;font-size:20px;opacity:.9}
.status{display:flex;justify-content:space-between;padding:14px 18px 0;font-size:14px}
.status .st{font-weight:700;font-size:16px}
.status .sub{color:#8a98a5;font-size:12px}
.dialwrap{flex:1;display:flex;flex-direction:column;align-items:center;justify-content:center;padding:10px}
.dial{width:230px;height:230px;border-radius:50%;background:radial-gradient(circle at 50% 38%,#3b85d6 0%,#1c4f86 45%,#0c294a 75%,#071a30 100%);box-shadow:0 0 0 10px #c9d2da,0 0 40px rgba(45,111,179,.55),inset 0 6px 18px rgba(255,255,255,.25);display:flex;align-items:center;justify-content:center;position:relative}
.dial:before{content:"";position:absolute;top:14px;left:50%;width:10px;height:10px;margin-left:-5px;border-radius:50%;background:#eaf3ff;box-shadow:0 0 8px #cfe6ff}
.temp{font-size:46px;font-weight:300;color:#fff;text-shadow:0 1px 4px rgba(0,0,0,.4)}
.setrow{display:flex;align-items:center;gap:24px;margin-top:18px}
.setrow button{width:54px;height:54px;border-radius:50%;border:none;background:var(--hdr);color:#fff;font-size:26px;font-weight:300}
.setrow button:active{background:var(--accent)}
.setrow .tval{font-size:14px;color:#5a6b78;min-width:78px;text-align:center;line-height:1.3}
.range{align-self:flex-end;color:var(--accent);font-weight:600;font-size:13px;padding:6px 18px 0}
.tray{background:var(--panel);padding:16px 6px 24px;display:flex;justify-content:space-around}
.btn{background:none;border:none;display:flex;flex-direction:column;align-items:center;gap:6px;color:#23303a;width:25%}
.orb{width:60px;height:60px;border-radius:50%;background:radial-gradient(circle at 50% 35%,#4a4f55 0%,#16191d 70%);display:flex;align-items:center;justify-content:center;font-size:24px;color:#cfd6dd;box-shadow:inset 0 2px 6px rgba(255,255,255,.15),0 2px 4px rgba(0,0,0,.4)}
.btn.on .orb{background:radial-gradient(circle at 50% 35%,#4aa3ff 0%,#13569e 70%);color:#fff;box-shadow:0 0 14px rgba(45,111,179,.9),inset 0 2px 6px rgba(255,255,255,.3)}
.btn .lbl{font-size:12px;font-weight:600}
.btn .sub2{font-size:11px;color:#7c8893}
.btn.on .sub2{color:var(--accent)}
</style></head>
<body><div class="app">
<div class="hdr">HOME<span class="gear">&#9881;</span></div>
<div class="status">
  <div><div class="st" id="state">--</div><div class="sub" id="mode">--</div></div>
  <div class="sub" id="time">--:--</div>
</div>
<div class="dialwrap">
  <div class="dial"><div class="temp" id="temp">--</div></div>
  <div class="setrow">
    <button onclick="send('down')">&minus;</button>
    <div class="tval">M&aring;l<br><span id="target">--</span>&deg;</div>
    <button onclick="send('up')">+</button>
  </div>
</div>
<div class="range" id="range">&nbsp;</div>
<div class="tray">
  <button class="btn" id="bp1" onclick="send('pump1')"><span class="orb">&#10058;</span><span class="lbl">Pumpe 1</span><span class="sub2" id="p1">OFF</span></button>
  <button class="btn" id="bp2" onclick="send('pump2')"><span class="orb">&#10058;</span><span class="lbl">Pumpe 2</span><span class="sub2" id="p2">OFF</span></button>
  <button class="btn" id="bl" onclick="send('light')"><span class="orb">&#9728;</span><span class="lbl">Lys</span><span class="sub2" id="li">OFF</span></button>
  <button class="btn" onclick="send('mode')"><span class="orb">&#9851;</span><span class="lbl">Mode</span><span class="sub2">skift</span></button>
</div>
</div>
<script>
var ws,P=['OFF','LAV','HØJ'],M=['Standard','Economy','Sleep'];
function send(c){if(ws&&ws.readyState==1)ws.send(c);}
function g(i){return document.getElementById(i);}
function tgl(el,on){el.classList.toggle('on',on);}
function render(d){
  g('temp').textContent=(d.temp<0)?'--':d.temp.toFixed(1);
  g('target').textContent=(d.target<0)?'--':d.target.toFixed(1);
  g('state').textContent=d.state||'--';
  g('mode').textContent=M[d.mode]||'';
  g('time').textContent=d.time||'--:--';
  g('range').textContent=(M[d.mode]||'')+(d.heater?' · Varmer':'');
  g('p1').textContent=P[d.pump1]||'OFF';tgl(g('bp1'),d.pump1>0);
  g('p2').textContent=P[d.pump2]||'OFF';tgl(g('bp2'),d.pump2>0);
  g('li').textContent=d.light?'ON':'OFF';tgl(g('bl'),d.light);
}
function connect(){
  ws=new WebSocket('ws://'+location.hostname+':81');
  ws.onmessage=function(e){try{var m=JSON.parse(e.data);if(m.data)render(m.data);}catch(x){}};
  ws.onclose=function(){g('state').textContent='offline';setTimeout(connect,2000);};
}
connect();
</script>
</body></html>)rawliteral";

void handleRoot() {
  webserver.send_P(200, "text/html", INDEX_HTML);
}

// PWA-manifest: gør siden installerbar ("Føj til startskærm") som standalone-app.
// Over lokal HTTP kommer Androids automatiske install-prompt ikke (kræver HTTPS),
// men manuel tilføjelse åbner i app-tilstand uden browser-bjælke.
static const char MANIFEST_JSON[] PROGMEM = R"rawliteral({
"name":"Spa",
"short_name":"Spa",
"start_url":"/",
"scope":"/",
"display":"standalone",
"orientation":"portrait",
"background_color":"#0e1116",
"theme_color":"#1b3a57",
"icons":[{"src":"/icon.svg","sizes":"any","type":"image/svg+xml","purpose":"any maskable"}]
})rawliteral";

// App-ikon: den blå temperatur-skive. Fuldt udfyldt baggrund så "maskable" ser pænt ud.
static const char ICON_SVG[] PROGMEM = R"rawliteral(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 512 512">
<defs><radialGradient id="g" cx="50%" cy="38%" r="65%">
<stop offset="0%" stop-color="#3b85d6"/><stop offset="55%" stop-color="#1c4f86"/><stop offset="100%" stop-color="#071a30"/>
</radialGradient></defs>
<rect width="512" height="512" fill="#0e2a4a"/>
<circle cx="256" cy="256" r="150" fill="url(#g)"/>
<circle cx="256" cy="138" r="12" fill="#eaf3ff"/>
<text x="256" y="284" font-size="74" fill="#ffffff" text-anchor="middle" font-family="Arial,Helvetica,sans-serif" font-weight="300">SPA</text>
</svg>)rawliteral";

void handleManifest() {
  webserver.send_P(200, "application/manifest+json", MANIFEST_JSON);
}

void handleIcon() {
  webserver.send_P(200, "image/svg+xml", ICON_SVG);
}

void handleSend() {

    if (webserver.hasArg("plain")== false){ //Check if body received
          webserver.send(400, "text/plain", "Body not received");
          return;
    }

    String message = webserver.arg("plain");
    webserver.send(200, "text/plain", message);
    Serial.printf("Send data: %s\n", message);
    sendBuffer.enqueue(message);
}

String getStatusJSON() {
  return String("{\"type\":\"status\",\"data\":{")
       + "\"temp\":"   + String(tubTemp, 1)
       + ",\"target\":" + String(tubTargetTemp, 1)
       + ",\"pump1\":"  + pump1State
       + ",\"pump2\":"  + pump2State
       + ",\"light\":"  + (lightState ? "true" : "false")
       + ",\"heater\":" + (heaterState ? "true" : "false")
       + ",\"mode\":"   + String((int)tubMode.getCurrentState())
       + ",\"power\":"  + String(tubpowerCalc, 1)
       + ",\"time\":\"" + timeString + "\""
       + ",\"state\":\"" + state + "\""
       + ",\"uptime\":" + lastUptime
       + "}}";
}

// Map an inbound WebSocket text command from the web-UI to a bus command.
// Reuses the same COMMAND_* macros and sendBuffer queue as the HomeAssistant controls.
void handleWebCommand(const String& cmd) {
  Serial.printf("WS cmd: %s\n", cmd.c_str());
  if      (cmd == "up")    sendBuffer.enqueue(COMMAND_UP);
  else if (cmd == "down")  sendBuffer.enqueue(COMMAND_DOWN);
  else if (cmd == "pump1") sendBuffer.enqueue(COMMAND_JET1);
  else if (cmd == "pump2") sendBuffer.enqueue(COMMAND_JET2);
  else if (cmd == "aux")   sendBuffer.enqueue(COMMAND_AUX);
  else if (cmd == "light") sendBuffer.enqueue(COMMAND_LIGHT);
  else if (cmd == "mode")  sendBuffer.enqueue(COMMAND_CHANGE_MODE);
  else if (cmd == "time")  sendBuffer.enqueue(COMMAND_TIME);
  else Serial.println("WS cmd: unknown");
}

void webSocketEvent(uint8_t num, WStype_t type, uint8_t * payload, size_t length) {

  switch (type) {
    case WStype_DISCONNECTED:
      Serial.printf("[%u] Disconnected!\n", num);
      break;
    case WStype_CONNECTED:
      {
        IPAddress ip = webSocket.remoteIP(num);
        Serial.printf("[%u] Connected from %d.%d.%d.%d url: %s\n", num, ip[0], ip[1], ip[2], ip[3], payload);

        // send message to client
        String json = getStatusJSON();
        Serial.println(json);
        webSocket.sendTXT(num, json);
      }
      break;
    case WStype_TEXT:
      {
        String cmd;
        cmd.reserve(length);
        for (size_t i = 0; i < length; i++) cmd += (char)payload[i];
        handleWebCommand(cmd);
      }
      break;
    case WStype_BIN:
    case WStype_ERROR:
    case WStype_FRAGMENT_TEXT_START:
    case WStype_FRAGMENT_BIN_START:
    case WStype_FRAGMENT:
    case WStype_FRAGMENT_FIN:
      break;
  }

}
