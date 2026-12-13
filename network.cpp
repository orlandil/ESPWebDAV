#include "network.h"
#include "serial.h"
#include "config.h"
#include "pins.h"
#include "ESP8266WiFi.h"
#include "ESPWebDAV.h"
#include "sdControl.h"
#include "timezone.h"

// Connect with the saved SSID/password, waiting up to WIFI_CONNECT_TIMEOUT.
// If it fails, handle() keeps trying every WIFI_RETRY_PERIOD (router still off after a power cut...)
bool Network::start() {
  haveConfig = true;
  wifiConnected = false;
  wifiConnecting = true;
  
  // the SSID/password are ours (EEPROM): the SDK need not write them to flash at every attempt
  WiFi.persistent(false);
  // Set hostname first
  WiFi.hostname(HOSTNAME);
  // Reduce startup surge current
  WiFi.setAutoConnect(false);
  WiFi.setAutoReconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setPhyMode(WIFI_PHY_MODE_11N);
  WiFi.begin(config.ssid(), config.password());
  lastBegin = millis();

  // Wait for connection
  unsigned long t0 = millis();
  while(WiFi.status() != WL_CONNECTED) {
    if(millis() - t0 > WIFI_CONNECT_TIMEOUT) {
      SERIAL_ECHOLN("");
      SERIAL_ECHOLN("WiFi not connected: trying again every minute");
      wifiConnecting = false;
      return false;
    }
    SERIAL_ECHO(".");
    delay(100);
  }
  SERIAL_ECHOLN("");

  onConnected();
  return true;
}

// Just connected (first time or after a loss): print the address, save the
// configuration, write ip.gcode if the address changed, start the server once
void Network::onConnected() {
  wifiConnected = true;
  wifiConnecting = false;

  SERIAL_ECHO("Connected to "); SERIAL_ECHOLN(config.ssid());
  SERIAL_ECHO("IP address: "); SERIAL_ECHOLN(WiFi.localIP());
  SERIAL_ECHO("RSSI: "); SERIAL_ECHOLN(WiFi.RSSI());
  SERIAL_ECHO("Mode: "); SERIAL_ECHOLN(WiFi.getPhyMode());
  SERIAL_ECHO("Asscess to SD at the Run prompt : \\\\"); SERIAL_ECHO(WiFi.localIP());SERIAL_ECHOLN("\\DavWWWRoot");

  config.save();
  fatTimeSetup();

  String sIp = WiFi.localIP().toString();
  if(sIp != savedIp && config.save_ip(sIp.c_str()) == 0)
    savedIp = sIp;

  if(!dav.started()) {
    dav.begin(SERVER_PORT);
    DBG_PRINTLN("FYSETC WebDAV server started");
  }
}

// Follow the WiFi state; reconnect when needed
void Network::poll() {
  bool up = WiFi.status() == WL_CONNECTED;
  if(up && !wifiConnected) {
    onConnected();
  }
  else if(!up && wifiConnected) {
    wifiConnected = false;
    lastBegin = millis();
    SERIAL_ECHOLN("WiFi lost, reconnecting");
  }
  else if(!up && haveConfig && millis() - lastBegin > WIFI_RETRY_PERIOD) {
    SERIAL_ECHOLN("Trying the WiFi again");
    WiFi.begin(config.ssid(), config.password());
    lastBegin = millis();
  }
}

bool Network::isConnected() {
  return wifiConnected;
}

bool Network::isConnecting() {
  return wifiConnecting;
}

// Serve one waiting client. The card is used only when the printer has left it alone
// for a while, and only if it can be mounted (retried at every request); a firmware
// update needs no card, but is refused while the printer is using it.
void Network::handle() {
  poll();
  if(!wifiConnected || !dav.isClientWaiting())
    return;

  // has other master been using the bus in last few seconds
  bool busReady = sdcontrol.canWeTakeBus();
  String reason;
  if(!busReady) {
    reason = "The printer is using the SD card - try again in 20 seconds";
  }
  else {
    sdcontrol.takeBusControl();
    if(!dav.mountSD())
      reason = String("No SD card (or not FAT16-FAT32)\n\nDetails: ") + dav.mountError();
  }
  dav.handleClient(reason, busReady);
  if(busReady)
    sdcontrol.relinquishBusControl();

  if(dav.restartRequested()) {
    SERIAL_ECHOLN("Firmware updated: restarting");
    delay(500);
    ESP.restart();
  }
}

Network network;
