#ifdef ESP32
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiAP.h>
#include <esp_task_wdt.h>
#include <driver/uart.h>
#else
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <ESP8266WiFiAP.h>
#include <ESP8266mDNS.h>
#include <SoftwareSerial.h>  // - https://github.com/plerup/espsoftwareserial
#endif
#include <ArduinoHA.h>
#include <ArduinoQueue.h>
#include <WebSocketsServer.h>
#include <WiFiUdp.h>
#include <WebOTA.h>

// ************************************************************************************************
// Start of config
// ************************************************************************************************

#define WDT_TIMEOUT 30

// Should we run as AP if we can't connect to WIFI?
// #define AP_FALLBACK

#include "wifi_secrets.h"
// Create file with the following
// *************************************************************************
// #define SECRET_SSID "";  /* Replace with your SSID */
// #define SECRET_PSK "";   /* Replace with your WPA2 passphrase */
// *************************************************************************

const char ssid[] = SECRET_SSID;
const char passphrase[] = SECRET_PSK;

#define BROKER_ADDR IPAddress(192, 168, 178, 42)  // Set the IP of your MQTT server
// #define BROKER_USERNAME "my-username"
// #define BROKER_PASSWORD "my-password"

byte mac[] = {0x00, 0x10, 0xFA, 0x6E, 0x38, 0x4A};  // Leave this value, unless you own multiple hot tubs

// Perform measurements or read nameplate values on your tub to define the power [kW]
// for each device in order to calculate tub power usage
const float POWER_HEATER = 2.8;
const float POWER_PUMP_CIRCULATION = 0.3;
const float POWER_PUMP1_LOW = 0.31;
const float POWER_PUMP1_HIGH = 1.3;
const float POWER_PUMP2_LOW = 0.3;
const float POWER_PUMP2_HIGH = 0.6;

// Tweak for your tub - would be nice to auto-learn in the future to allow for outside temp etc
const int MINUTES_PER_DEGC = 45;

#define DELAY_TIME_DEFAULT 20
int delayTime = DELAY_TIME_DEFAULT;


#ifdef T_CAN485
// LilyGo T-CAN485 - ESP32 with built-in (auto-direction) RS485 transceiver.
// Pins per LilyGo official example / Battery-Emulator hw_lilygo.h.
#define tub Serial2
#define tubUART UART_NUM_2
#define RX_PIN 21
#define TX_PIN 22
#define RTS_PIN_DEF 33     // dummy RS485-direction pin: transceiver is auto-direction, so nothing is wired here
#define PIN_5_PIN_DEF 25   // panel-select (pin5) input - REQUIRED in live/control mode (unused only in CAPTURE_MODE)
#define T_CAN485_5V_EN 16  // enable on-board 5V boost (powers the RS485 chip)
#define T_CAN485_EN    17  // RS485 chip enable (RE)
#define T_CAN485_SE    19  // RS485 auto-direction enable (SHDN)
// The T-CAN485 transceiver may idle inverted vs a MAX485, which decodes the bus as
// garbage (no FA/AE/FB). Set true to invert RX. Flip this if capture shows no FA messages.
// false = correct A/B wiring (pin 1->A, pin 3->B); true compensates for swapped A/B.
#define T_CAN485_INVERT_RX false

#elif RSC3
#define tub Serial1
#define tubUART UART_NUM_1
#define RX_PIN 3
#define TX_PIN 10
#define RTS_PIN_DEF 5  // RS485 direction control, RequestToSend TX or RX, required for MAX485 board.
#define PIN_5_PIN_DEF 6

#include <Adafruit_NeoPixel.h>
//Adafruit_NeoPixel pixels(1, 4, NEO_GRB + NEO_KHZ800);

#elif ESP32
#define tub Serial2
#define tubUART UART_NUM_2
#define RX_PIN 19
#define TX_PIN 23
#define RTS_PIN_DEF 22  // RS485 direction control, RequestToSend TX or RX, required for MAX485 board.
#define PIN_5_PIN_DEF 18
#else
SoftwareSerial tub;
#define RX_PIN D6
#define TX_PIN D7
#define PIN_5_PIN D4
#define RTS_PIN D1  // RS485 direction control, RequestToSend TX or RX, required for MAX485 board.
#endif

#ifndef LED_BUILTIN  // generic esp32dev (e.g. T-CAN485) has no built-in LED macro
#define LED_BUILTIN 2
#endif

// Uncomment if you have dual-speed pump
 #define PUMP1_DUAL_SPEED
 #define PUMP2_DUAL_SPEED
// #define AUX_DUAL_SPEED

// #define USE_FAHRENHEIT

// Capture mode: dump every raw bus message (full real length, incl. the trailing
// checksum byte the normal parser drops) over Serial + telnet as "CAP:<hex>".
// Used to reverse-engineer the message checksum. Normal MQTT/HA/web processing is paused.
// Uncomment the line below to enable capture mode (any build); comment it out again for
// normal live/web/control mode. (Alternatively add -D CAPTURE_MODE to a build's flags.)
// #define CAPTURE_MODE

// ************************************************************************************************
// End of config
// ************************************************************************************************

#include "constants.h"

WiFiClient clients[1];

HADevice device(mac, sizeof(mac));
HAMqtt mqtt(clients[0], device, 30);
HASensorNumber temp("temp", HANumber::PrecisionP1);
HASensorNumber targetTemp("targetTemp", HANumber::PrecisionP1);
HASensorNumber timeToTemp("timeToTemp");
HASensor currentState("status");
HASensor haTime("time");
HASelect tubMode("mode");
HASensorNumber uptime("uptime");
HASelect pump1("pump1");
HASelect pump2("pump2");
HASelect aux("aux");
HABinarySensor heater("heater");
HASwitch light("light");
HASensorNumber tubpower("tubpower", HANumber::PrecisionP1);
HASensorNumber commandQueueSize("commandQueueSize",  HANumber::PrecisionP0);
HASensorNumber timeSinceMsgStartSensor("timeSinceMsgStart",  HANumber::PrecisionP0);

HAButton btnUp("up");
HAButton btnDown("down");
HAButton btnMode("btnMode");
HAButton btnTime("btnTime");

// Not really HVAC device, but only way to get controls to set
HAHVAC hvac("temp", HAHVAC::TargetTemperatureFeature);

#define MAX_SRV_CLIENTS 2
WiFiServer server(23);
WiFiClient serverClients[MAX_SRV_CLIENTS];

WebSocketsServer webSocket = WebSocketsServer(81);
#ifdef ESP32
WebServer webserver(80);
#else
ESP8266WebServer webserver(80);
#endif

int pump1State = 0;
int pump2State = 0;
int heaterState = 0;  // 0=off, 1=on, 2=verifying
boolean lightState = false;
float tubpowerCalc = 0;
double tubTemp = -1;
double tubTargetTemp = -1;
String state = "unknown";
bool commandPending;

ArduinoQueue<String> sendBuffer(30);  // TODO: might be better bigger for large temp changes. Would need testing
unsigned long msgStartTime;
unsigned long timeSinceMsgStart;

String result = "";       // hex of last message, kept for telnet debug
String lastRaw = "";      // FA14 status tail, used to detect status changes
String lastRaw3 = "";     // command echo, used to detect command acceptance
String lastJSON = "";
uint32_t lastUptime = 0;
String timeString = "";
int msgLength = 0;
boolean panelDetected = false;
const unsigned long readBytesTimeout = 2500; // Timeout in microseconds (2.5 ms)

#include "telnet.h"
#include "webstatus.h"

byte nibble(char c);
void hexCharacterStringToBytes(byte* byteArray, const char* hexString);
void handleMessage(size_t len, uint8_t buf[]);
String HexString2TimeString(String hexstring);
String HexString2ASCIIString(String hexstring);
void sendCommand();

void clearRXbuffer(void) {
        // clear the rx buffer
    #if defined(ESP32) || defined(RSC3)
    uart_flush(tubUART);
    #else
    // not tested but according to the code flush clears the buffer
    // https://github.com/plerup/espsoftwareserial/blob/main/src/SoftwareSerial.cpp#L434
    tub.flush();
    #endif
}

// Triggered when pin5 falling - ie our panel is selected
// clears serial receive buffer
void IRAM_ATTR panelSelected() {
    msgStartTime = micros();
    clearRXbuffer();
}

/**
 * @brief enable interrupt for pin5 falling level change so we can clear the rx buffer
 *  every time our panel is selected
 */
void attachPanelInterrupt() {
    attachInterrupt(digitalPinToInterrupt(PIN_5_PIN_DEF), panelSelected, FALLING);
}

void sendCommand(String command, int count) {
    Serial.printf("Sending %s - %u times\n", command.c_str(), count);
    for (int i = 0; i < count; i++) {
        sendBuffer.enqueue(command.c_str());
    }
}

void setOption(int currentIndex, int targetIndex, int options, String command = COMMAND_DOWN) {
    if (targetIndex > currentIndex) {
        sendCommand(command, (targetIndex - currentIndex));
    } else if (currentIndex != targetIndex) {
        int presses = (options - currentIndex) + targetIndex;
        sendCommand(command, presses);
    }
}

void onSwitchStateChanged(bool state, HASwitch* sender) {
    Serial.printf("Switch %s changed - ", sender->getName());
    if (state != lightState) {
        Serial.println("Toggle");
        sendBuffer.enqueue(COMMAND_LIGHT);
    } else {
        Serial.println("No change needed");
    }
}

void onPumpSwitchStateChanged(int8_t index, HASelect* sender) {
    Serial.printf("onPumpSwitchStateChanged %s %u\n", sender->getName(), index);
    int currentIndex = sender->getCurrentState();
    String command = COMMAND_JET1;
    int options = PUMP1_STATE_HIGH + 1;
    if (sender->getName() == "Pump2") {
        command = COMMAND_JET2;
        options = PUMP2_STATE_HIGH + 1;
    }
    else if (sender->getName() == "Aux") {
        command = COMMAND_AUX;
        options = AUX_STATE_HIGH + 1;
    }
    setOption(currentIndex, index, options, command);
}

void onModeSwitchStateChanged(int8_t index, HASelect* sender) {
    Serial.printf("Mode Switch changed - %u\n", index);
    int currentIndex = sender->getCurrentState();
    int options = 3;
    sendBuffer.enqueue(COMMAND_CHANGE_MODE);
    setOption(currentIndex, index, options);
    sendBuffer.enqueue(COMMAND_CHANGE_MODE);
}

void onButtonPress(HAButton* sender) {
    String name = sender->getName();
    Serial.printf("Button press - %s\n", name);
    if (name == "Up") {
        sendBuffer.enqueue(COMMAND_UP);
    } else if (name == "Down") {
        sendBuffer.enqueue(COMMAND_DOWN);
    } else if (name == "Mode") {
        sendBuffer.enqueue(COMMAND_CHANGE_MODE);
    } else if (name == "Time") {
        sendBuffer.enqueue(COMMAND_TIME);
    } else {
        Serial.printf("Unknown button %s\n", name);
    }
}

void onTargetTemperatureCommand(HANumeric temperature, HAHVAC* sender) {
    float temperatureFloat = temperature.toFloat();

    Serial.print("Set target temperature: ");
    Serial.println(temperatureFloat);

    if (tubTargetTemp < 0) {
        Serial.println("ERROR: can't adjust target as current value not known");
        sendBuffer.enqueue(
            COMMAND_UP);  // Enter set temp mode - won't change, but should allow us to capture the set target value
        return;
    }

    int target = temperatureFloat * 2;  // 0.5 inc so double
    int current = tubTargetTemp * 2;
    sendBuffer.enqueue(COMMAND_UP);  // Enter set temp mode

    if (temperatureFloat > tubTargetTemp) {
        for (int i = 0; i < (target - current); i++) {
            Serial.println("Raise the temp");
            sendBuffer.enqueue(COMMAND_UP);
        }
    } else {
        for (int i = 0; i < (current - target); i++) {
            Serial.println("Lower the temp");
            sendBuffer.enqueue(COMMAND_DOWN);
        }
    }

    // sender->setTargetTemperature(temperature); // report target temperature back to the HA panel - better to see what
    // the control unit reports that assume our commands worked
}

void setPixel(uint8_t color) {
#ifdef RSC3X
    switch(color) {
        case 0:
            pixels.setPixelColor(0, pixels.Color(255,0,0));
            break;
        case 1:
            pixels.setPixelColor(0, pixels.Color(0,255,0));
            break;
        case 2:
            pixels.setPixelColor(0, pixels.Color(0,0,255));
            break;
        case 3:
            pixels.setPixelColor(0, pixels.Color(255,255,0));
            break;
        case 4:
            pixels.setPixelColor(0, pixels.Color(255,0,255));
            break;
    }     
    pixels.show();
#endif
}

void MQTTUpdate(void *pvParameters) {
    for (;;) {
        mqtt.loop();
        delay(100);
    }
}


boolean isConnected = false;
TaskHandle_t MQTTUpdateTask;
void setup() {
    Serial.begin(115200);
    delay(1000);

#ifdef RSC3X
    pixels.begin();
    pixels.setBrightness(255);
    setPixel(STATUS_BOOT);
#else    
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, HIGH);
#endif

    // Make sure you're in station mode
    WiFi.mode(WIFI_STA);

    Serial.println("");
    Serial.print(F("Connecting to "));
    Serial.print(ssid);

    if (passphrase != NULL)
        WiFi.begin(ssid, passphrase);
    else
        WiFi.begin(ssid);

    int sanity = 0;
    while (sanity < 20) {
        sanity++;
        if (WiFi.status() == WL_CONNECTED) {
            Serial.println("");
            Serial.print(F("Connected with IP: "));
            Serial.println(WiFi.localIP());
            break;
        } else {
            delay(500);
            Serial.print(".");
        }
    }
    setPixel(STATUS_WIFI);

    if (WiFi.status() != WL_CONNECTED) {
#ifdef AP_FALLBACK
        Serial.print("\n\nWifi failed, flip to fallback AP\n");
        WiFi.softAP("hottub", "Balboa");
        IPAddress myIP = WiFi.softAPIP();
        Serial.print("AP IP address: ");
        Serial.println(myIP);
#else
        Serial.print("\n\nWifi failed, reboot\n");
        delay(1000);
        ESP.restart();
#endif
    }

    pinMode(RTS_PIN_DEF, OUTPUT);
    Serial.printf("Setting pin %u LOW\n", RTS_PIN_DEF);
    digitalWrite(RTS_PIN_DEF, LOW);
    pinMode(PIN_5_PIN_DEF, INPUT);

#ifdef T_CAN485
    // Power and enable the on-board RS485 transceiver (auto-direction).
    pinMode(T_CAN485_5V_EN, OUTPUT); digitalWrite(T_CAN485_5V_EN, HIGH);
    pinMode(T_CAN485_EN, OUTPUT);    digitalWrite(T_CAN485_EN, HIGH);
    pinMode(T_CAN485_SE, OUTPUT);    digitalWrite(T_CAN485_SE, HIGH);
#endif
#ifdef T_CAN485
    // Direct 115200 begin with optional RX inversion (the 9600->115200 dance is a
    // workaround for a different board's begin() hang and isn't needed here).
    Serial.printf("T-CAN485 serial pins %u,%u invertRX=%d\n", RX_PIN, TX_PIN, T_CAN485_INVERT_RX);
    tub.begin(115200, SERIAL_8N1, RX_PIN, TX_PIN, T_CAN485_INVERT_RX);
#elif defined(ESP32)
    Serial.printf("Setting serial port as pins %u, %u\n", RX_PIN, TX_PIN);
    tub.begin(9600, SERIAL_8N1, RX_PIN, TX_PIN);
    while (tub.available() > 0) {  // workarond for bug with hanging during Serial2.begin -
                                   // https://github.com/espressif/arduino-esp32/issues/5443
        Serial.read();
    }
    Serial.printf("Set serial port as pins %u, %u\n", RX_PIN,
                  TX_PIN);  // added here to see if line about was where the hang was
    tub.updateBaudRate(115200);
#endif

#ifndef CAPTURE_MODE
    attachPanelInterrupt();  // passive sniffer must NOT flush the RX buffer on pin5 edges
#endif

    webota
        .onStart([]() {
            Serial.println("Start updating");
            detachInterrupt(digitalPinToInterrupt(PIN_5_PIN_DEF));
        })
        .onEnd([]() {
            Serial.println("\nOTA End");
            attachPanelInterrupt();
        })
        .onError([](ota_error_t error) {
            Serial.printf("Error[%u]: ", error);
            if (error == OTA_AUTH_ERROR) Serial.println("Auth Failed");
            else if (error == OTA_BEGIN_ERROR) Serial.println("Begin Failed");
            else if (error == OTA_CONNECT_ERROR) Serial.println("Connect Failed");
            else if (error == OTA_RECEIVE_ERROR) Serial.println("Receive Failed");
            else if (error == OTA_END_ERROR) Serial.println("End Failed");
            attachPanelInterrupt();
        });

#ifdef CAPTURE_MODE
    init_wifi(ssid, passphrase, "hottub-capture");  // separate hostname so it won't clash with the live device
#else
    init_wifi(ssid, passphrase, "hottub-sensor");
#endif
    webota.init(8080, "/update");

    // start telnet server
    server.begin();
    server.setNoDelay(true);

    // start web
    webserver.on("/", handleRoot);
    webserver.on("/send", handleSend);
    webserver.on("/manifest.json", handleManifest);
    webserver.on("/icon.svg", handleIcon);
    webserver.begin();
    webSocket.begin();
    webSocket.onEvent(webSocketEvent);

    // Home Assistant
    device.setName("Hottub");
    device.setSoftwareVersion("0.2.4");
    device.setManufacturer("Balboa");
    device.setModel("GL2000");

    temp.setDeviceClass("temperature");
    temp.setName("Tub temperature");

    targetTemp.setDeviceClass("temperature");
    targetTemp.setName("Target Tub temp");

#ifndef USE_FAHRENHEIT
    temp.setUnitOfMeasurement("°C");
    targetTemp.setUnitOfMeasurement("°C");
#else
    temp.setUnitOfMeasurement("°F");
    targetTemp.setUnitOfMeasurement("°F");
#endif

    timeToTemp.setName("Time to temp");
    timeToTemp.setUnitOfMeasurement("min");
    timeToTemp.setDeviceClass("duration");
    timeToTemp.setIcon("mdi:clock");

    currentState.setName("Status");

    pump1.setName("Pump1");
#ifdef PUMP1_DUAL_SPEED
    pump1.setOptions("Off;Medium;High");
#else
    pump1.setOptions("Off;High");
#endif
    pump1.setIcon("mdi:chart-bubble");
    pump1.onCommand(onPumpSwitchStateChanged);

    pump2.setName("Pump2");
#ifdef PUMP2_DUAL_SPEED
    pump2.setOptions("Off;Medium;High");
#else
    pump2.setOptions("Off;High");
#endif
    pump2.setIcon("mdi:chart-bubble");
    pump2.onCommand(onPumpSwitchStateChanged);

    aux.setName("Aux");
#ifdef AUX_DUAL_SPEED
    aux.setOptions("Off;Medium;High");
#else
    aux.setOptions("Off;High");
#endif
    aux.setIcon("mdi:chart-bubble");
    aux.onCommand(onPumpSwitchStateChanged);


    heater.setName("Heater");
    heater.setIcon("mdi:radiator");
    light.setName("Light");
    light.onCommand(onSwitchStateChanged);

    haTime.setName("Time");

    commandQueueSize.setName("Command Queue");
    timeSinceMsgStartSensor.setName("Command Time");

    tubMode.setName("Mode");
    tubMode.setOptions("Standard;Economy;Sleep");
    tubMode.onCommand(onModeSwitchStateChanged);

    uptime.setName("Uptime");
    uptime.setUnitOfMeasurement("seconds");
    uptime.setDeviceClass("duration");

    tubpower.setName("Tub Power");
    tubpower.setUnitOfMeasurement("kW");
    tubpower.setDeviceClass("power");

    btnUp.setName("Up");
    btnDown.setName("Down");
    btnMode.setName("Mode");
    btnTime.setName("Time");

    btnUp.onCommand(onButtonPress);
    btnDown.onCommand(onButtonPress);
    btnMode.onCommand(onButtonPress);
    btnTime.onCommand(onButtonPress);

    hvac.onTargetTemperatureCommand(onTargetTemperatureCommand);
    hvac.setModes(HAHVAC::AutoMode);
    hvac.setMode(HAHVAC::AutoMode, true);
    hvac.setName("Target Temp");
    hvac.setMinTemp(26);
    hvac.setMaxTemp(40);
    hvac.setTempStep(0.5);

#ifndef CAPTURE_MODE  // MQTT not needed while reverse-engineering - capture goes over telnet
#ifdef BROKER_USERNAME
    mqtt.begin(BROKER_ADDR, BROKER_USERNAME, BROKER_PASSWORD);
#else
    mqtt.begin(BROKER_ADDR);
#endif
  xTaskCreatePinnedToCore(MQTTUpdate, "MQTTUpdate", 10000, NULL, 1, &MQTTUpdateTask, 1);
#endif

#ifdef ESP32
    Serial.println("Configuring WDT...");
    esp_task_wdt_init(WDT_TIMEOUT, true);  // enable panic so ESP32 restarts
    esp_task_wdt_add(NULL);                // add current thread to WDT watch
#endif
    Serial.println("End of setup");
    digitalWrite(LED_BUILTIN, LOW);
}


/*
 * waitforGLBytes checks the first byte in the serial buffer
 * since we've cleared the serial buffer when pin5 went low
 * there will only be data meant for our panel in the buffer.
 * Depending on the message type, wait for the expected number
 * of bytes to be available with a timeout of 2ms
 * returns number of bytes to read
 */
int waitforGLBytes() {
    int msgLength = 0;
    setPixel(STATUS_OK);
    // define message length from starting Byte
    switch (tub.peek()) {
        case 0xFA:
            msgLength = 23;
            break;
        case 0xAE:
            msgLength = 16;
            break;
        case 0xFB:
            msgLength = 9;
            break;
        default:
            Serial.print("Unknown message start Byte: ");
            int unknownByte = tub.read();
            Serial.println(unknownByte, HEX);
            return 0;
    }
    // we'll wait here for up to 2.5ms until the expected number of bytes are available
    unsigned long startTime = micros();
    while (tub.available() < msgLength) {
        if (micros() - startTime >= readBytesTimeout) {
            Serial.printf("Timeout: %u bytes not available in 2.5ms\n", msgLength);
            return 0;
        }
    }
    return msgLength;
}
#ifdef CAPTURE_MODE
// Passive bus sniffer for checksum reverse-engineering.
// Listens to ALL traffic on the RS485 bus (no panel-select needed) and splits it into
// bursts on bus-idle gaps. Each burst - which captures the REAL message length including
// the trailing checksum byte the normal parser drops - is dumped as one "CAP:<hex>" line
// over Serial + telnet. Works on any board wired only to RS485 A/B + GND.
void captureRaw() {
    static uint8_t buf[256];
    static int n = 0;
    static unsigned long lastByte = 0;

    while (tub.available() > 0) {
        uint8_t b = (uint8_t)tub.read();
        if (n < (int)sizeof(buf)) buf[n++] = b;
        lastByte = micros();
    }

    // Emit once the bus has been idle for >3ms (a real inter-burst gap at 115200 baud)
    if (n > 0 && (micros() - lastByte) > 3000) {
        String line = "CAP:";
        for (int i = 0; i < n; i++) {
            if (buf[i] < 0x10) line += '0';
            line += String(buf[i], HEX);
        }
        Serial.println(line);
        telnetSend(line);
        n = 0;
    }
}
#endif

void readSerial(bool panelSelect) {
    // is data available and we are selected
    if ((panelSelect == LOW) && (tub.available() > 0)) {
        int msgLength = waitforGLBytes();
        // only do something if we've got a message
        if (msgLength > 0) {
            uint8_t buf[msgLength];
            tub.read(buf, msgLength);
            handleMessage(msgLength, buf);
        }
    }
    else {
        if(panelDetected) {
            setPixel(STATUS_WAITING_DATA);
        }
        else {
            setPixel(STATUS_WAITING_PANEL);
        }
    }
}
void loop() {
#ifdef CAPTURE_MODE
    captureRaw();          // passive bus sniffer - non-blocking, no panel-select needed
    telnetLoop();
    webota.handle();
#ifdef ESP32
    esp_task_wdt_reset();
#endif
    return;  // capture only - skip normal processing
#endif
    bool panelSelect = (GPIO.in >> PIN_5_PIN_DEF) & 0x1;  // LOW when we are meant to read data
    readSerial(panelSelect);
    commandQueueSize.setValue((u_int8_t) sendBuffer.itemCount());

    if (panelSelect == HIGH || !panelDetected) {  // Controller talking to other topside panels - we are in effect idle

        if(panelSelect == HIGH) {
            panelDetected = true;
        }
        else {
            state = "Panel select (pin5) not detected";
            currentState.setValue(state.c_str());
        }

        webota.handle();
    
        telnetLoop();

        if (sendBuffer.isEmpty() || !panelDetected) {  // Only handle status is we aren't trying to send commands, webserver and websocket
                                     // can both block for a long time

            webserver.handleClient();
            webSocket.loop();

            if (webSocket.connectedClients(false) > 0) {
                String json = getStatusJSON();
                if (json != lastJSON) {
                    webSocket.broadcastTXT(json);
                    lastJSON = json;
                }
            }
        }
    }

    if (((millis() / 1000) - lastUptime) >= 15) {
        lastUptime = millis() / 1000;
        uptime.setValue(lastUptime);
    }

#ifdef ESP32
    esp_task_wdt_reset();
#endif
}

void handleMessage(size_t len, uint8_t buf[]) {
    //      Serial.print("message = ");
    //      Serial.println(result);
    // check if we need to send command first
    if (buf[0] == 0xFA) {
        sendCommand();
    }
    // Build a hex string of the message - kept for telnet debug and change detection only
    result = "";
    for (int i = 0; i < len; i++) {
        if (buf[i] < 0x10) {
            result += '0';
        }
        result += String(buf[i], HEX);
    }

    // FA14 = status / control message from the controller to our panel
    // fa1433343043 = header + "340" + 'C' = 34.0C
    if (buf[0] == 0xFA && buf[1] == 0x14) {

        // Byte 5: temperature unit ('C'=0x43, 'F'=0x46, '-'=0x2D when temp unknown)
        uint8_t unit = buf[5];

        // Only the C/F/- variants are status messages we can decode
        if (unit == 0x43 || unit == 0x46 || unit == 0x2D) {
            tubpowerCalc = 0;

            // Byte 6: pump bitfield
            //   bits 0-1 = pump1 (0=off, 1=low, 2=high)
            //   bits 2-3 = pump2 (0=off, 1=low, 2=high)
            uint8_t p1 = buf[6] & 0x03;
            uint8_t p2 = (buf[6] >> 2) & 0x03;

            // Map "high" to the configured high index so single-speed selects stay in range
            pump1State = (p1 == 2) ? PUMP1_STATE_HIGH : p1;
            pump2State = (p2 == 2) ? PUMP2_STATE_HIGH : p2;

            if (p1 == 1) tubpowerCalc += POWER_PUMP1_LOW;
            if (p1 == 2) tubpowerCalc += POWER_PUMP1_HIGH;
            if (p2 == 1) tubpowerCalc += POWER_PUMP2_LOW;
            if (p2 == 2) tubpowerCalc += POWER_PUMP2_HIGH;

            // Byte 7: heater (high nibble, 0=off/1=on/2=verifying) and light (low nibble, 3=on)
            heaterState = (buf[7] >> 4) & 0x03;
            if (heaterState) {  // verifying (2) still draws power, so treat as on
                tubpowerCalc += POWER_HEATER;
            }
            tubpower.setValue(tubpowerCalc);

            lightState = (buf[7] & 0x03) != 0;

            // Bytes 8-21 form the status tail - only do the rest of the work when it changes.
            // The trailing checksum byte means a temperature change also changes this range.
            String newRaw = result.substring(17, 44);
            if (lastRaw != newRaw) {
                lastRaw = newRaw;

                // Byte 8 (low nibble): operating mode
                uint8_t mode = buf[8] & 0x0F;
                switch (mode) {
                    case 0x1: state = "Standard";             tubMode.setState(MODE_IDX_STD); break;
                    case 0x2: state = "Economy";              tubMode.setState(MODE_IDX_ECO); break;
                    case 0x4: state = "Sleep";                tubMode.setState(MODE_IDX_SLP); break;
                    case 0x9: state = "Circulation";          tubMode.setState(MODE_IDX_STD); break;  // TODO: confirm index
                    case 0xA: state = "Cleaning";             break;  // mode unknown during cleaning
                    case 0xB:
                    case 0x3: state = "Std in Eco";           tubMode.setState(MODE_IDX_STD); break;  // STD for 1 hour only
                    case 0xC: state = "Circulation in sleep"; tubMode.setState(MODE_IDX_SLP); break;
                    default:  state = "Unknown mode " + String(mode, HEX); break;
                }

                // Byte 9: menu mode (overrides the state text above when in a menu)
                uint8_t menu = buf[9];
                switch (menu) {
                    case 0x00:                            break;  // idle - keep mode state set above
                    case 0x46: state = "Set Temperature"; break;
                    case 0x4C: state = "Set Mode";        break;
                    case 0x5A: state = "Standby";         break;  // WT: not confirmed if this is setting vs in standby
                    default:   state = "Menu " + String(menu, HEX); break;
                }

                // Bytes 14-15: time HH:MM (0xFF = unknown)
                if (buf[14] != 0xFF && buf[15] != 0xFF) {
                    timeString = HexString2TimeString(result.substring(28, 32));
                } else {
                    timeString = "--:--";
                }
                haTime.setValue(timeString.c_str());

                // Byte 17: command echo (0x01 = temp up, 0x02 = temp down, 0x00 = idle)
                uint8_t cmdEcho = buf[17];
                if (cmdEcho == 0x01) {
                    state = "Temp Up";
                } else if (cmdEcho == 0x02) {
                    state = "Temp Down";
                }

                // Detect when the controller has accepted our command (echo bytes changed)
                String cmd = result.substring(34, 44);
                if (!lastRaw3.equals(cmd)) {
                    if (commandPending) {
                        commandPending = false;
                        sendBuffer.dequeue();
                        Serial.printf("YAY: command response : %u\n", timeSinceMsgStart);
                        timeSinceMsgStartSensor.setValue((int) timeSinceMsgStart);
                    }
                    lastRaw3 = cmd;
                }

                if (unit == 0x43 || unit == 0x46) {  // 'C' or 'F' - actual temperature present
                    // Bytes 2-4 are ASCII digits, value is tenths of a degree
                    char digits[4] = {(char)buf[2], (char)buf[3], (char)buf[4], '\0'};
                    double tmp = atoi(digits) / 10.0;
                    if (menu == 0x46) {
                        tubTargetTemp = tmp;
                        targetTemp.setValue((float)tubTargetTemp);
                        if (sendBuffer.isEmpty()) {  // suppress setting the target while we are changing it
                            hvac.setTargetTemperature((float)tubTargetTemp);
                        }
                        Serial.printf("Sent target temp data %f\n", tubTargetTemp);
                    } else {
                        if (tubTemp != tmp) {
                            tubTemp = tmp;
                            temp.setValue((float)tubTemp);
                            hvac.setCurrentCurrentTemperature((float)tubTemp);
                            Serial.printf("Sent temp data %f\n", tubTemp);
                        }
                        if (heaterState && (tubTemp < tubTargetTemp)) {
                            double tempDiff = (tubTargetTemp - tubTemp);
                            float timeToTempValue = (tempDiff * MINUTES_PER_DEGC);
                            timeToTemp.setValue(timeToTempValue);
                        } else {
                            timeToTemp.setValue((float) 0);
                        }
                    }
                }
                // unit == 0x2D : temperature currently unknown, nothing to publish

                if (heaterState) {
                    hvac.setMode(HAHVAC::HeatMode);
                } else if (tubMode.getCurrentState() == MODE_IDX_STD) {
                    hvac.setMode(HAHVAC::AutoMode);
                } else {
                    hvac.setMode(HAHVAC::OffMode);
                }

                currentState.setValue(state.c_str());
            }

            pump1.setState(pump1State);
            pump2.setState(pump2State);
            heater.setState(heaterState);
            light.setState(lightState);
        }
        // FA14 but not a C/F/- status message - nothing to publish

    } else if (buf[0] == 0xAE && buf[1] == 0x0D) {
        // AE0D message - structure not yet decoded, nothing to publish

    } else if (buf[0] != 0xFB) {  // FB messages are known but carry nothing we publish
        Serial.printf("Unknown message (%u): ", result.length());
        Serial.println(result);
        telnetSend("U: " + result);
    }
}

unsigned long lastCmdTime = 0;
void sendCommand() {
    if (sendBuffer.isEmpty()) {
        return;
    }
    if((millis() - lastCmdTime) >= 400) {
        lastCmdTime = millis();
        commandPending = true;
        digitalWrite(RTS_PIN_DEF, HIGH);
        digitalWrite(LED_BUILTIN, HIGH);

        timeSinceMsgStart = micros() - msgStartTime;
        delayMicroseconds(delayTime);
        // Serial.println("Sending " + sendBuffer);
        byte byteArray[9] = {0};
        hexCharacterStringToBytes(byteArray, sendBuffer.getHead().c_str());
        tub.write(byteArray, sizeof(byteArray));
        if (digitalRead(PIN_5_PIN_DEF) != LOW) {
            Serial.printf("ERROR: Pin5 went high before command before flush : %u\n", delayTime);
            delayTime = DELAY_TIME_DEFAULT;
            sendBuffer.dequeue();
        }
        // wait for tx to finish and flush the rx buffer
        tub.flush(true);
        if (digitalRead(PIN_5_PIN_DEF) == LOW) {
            // sendBuffer.dequeue(); // TODO: trying to resend now till we see response
            Serial.printf("Sent with delay of %u interval:%u\n", delayTime, timeSinceMsgStart);
            // delayTime += 10;
        }
        else {
          Serial.println("ERROR: Pin5 went high before command could be sent after flush");
        }
        delay(1);
        digitalWrite(RTS_PIN_DEF, LOW);
        digitalWrite(LED_BUILTIN, LOW);
    }
}

String HexString2TimeString(String hexstring) {
    // Convert "HHMM" in HEX to "HH:MM" with decimal representation
    String time = "";
    int hour = strtol(hexstring.substring(0, 2).c_str(), NULL, 16);
    int minute = strtol(hexstring.substring(2, 4).c_str(), NULL, 16);

    if (hour < 10) time.concat("0");  // Add leading zero
    time.concat(hour);
    time.concat(":");
    if (minute < 10) time.concat("0");  // Add leading zero
    time.concat(minute);

    return time;
}

String HexString2ASCIIString(String hexstring) {
    String temp = "", sub = "", result;
    char buf[3];
    for (int i = 0; i < hexstring.length(); i += 2) {
        sub = hexstring.substring(i, i + 2);
        sub.toCharArray(buf, 3);
        char b = (char)strtol(buf, 0, 16);
        if (b == '\0') break;
        temp += b;
    }
    return temp;
}

void hexCharacterStringToBytes(byte* byteArray, const char* hexString) {
    bool oddLength = strlen(hexString) & 1;

    byte currentByte = 0;
    byte byteIndex = 0;

    for (byte charIndex = 0; charIndex < strlen(hexString); charIndex++) {
        bool oddCharIndex = charIndex & 1;

        if (oddLength) {
            // If the length is odd
            if (oddCharIndex) {
                // odd characters go in high nibble
                currentByte = nibble(hexString[charIndex]) << 4;
            } else {
                // Even characters go into low nibble
                currentByte |= nibble(hexString[charIndex]);
                byteArray[byteIndex++] = currentByte;
                currentByte = 0;
            }
        } else {
            // If the length is even
            if (!oddCharIndex) {
                // Odd characters go into the high nibble
                currentByte = nibble(hexString[charIndex]) << 4;
            } else {
                // Odd characters go into low nibble
                currentByte |= nibble(hexString[charIndex]);
                byteArray[byteIndex++] = currentByte;
                currentByte = 0;
            }
        }
    }
}

byte nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;  // Not a valid hexadecimal character
}
