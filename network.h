#ifndef _NETWORK_H_
#define _NETWORK_H_

#include <Arduino.h>

#define HOSTNAME		"FYSETC"
#define SERVER_PORT		80

#define WIFI_CONNECT_TIMEOUT 30000UL
#define WIFI_RETRY_PERIOD    60000UL	// not connected: try WiFi.begin() again this often

class Network {
public:
  bool start();
  bool isConnected();
  bool isConnecting();
  void handle();

private:
  void onConnected();
  void poll();

  bool wifiConnected = false;
  bool wifiConnecting = true;
  bool haveConfig = false;		// start() was called at least once
  unsigned long lastBegin = 0;
  String savedIp;				// ip.gcode already written for this address
};

extern Network network;

#endif
