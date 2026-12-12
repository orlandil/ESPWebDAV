#include <ESP8266WiFi.h>
#include <SPI.h>
#include <SdFat.h>
#include <EEPROM.h>
#include "pins.h"
#include "config.h"
#include "serial.h"
#include "sdControl.h"
#include "ESPWebDAV.h"
#include "timezone.h"

// "+1", "-5", "+5:30", "5.5" -> minutes from UTC; false if not valid
static bool parseTimeZone(const String &v, int &minutes) {
  if(v.length() == 0) return false;
  int sign = 1, i = 0;
  if(v[0] == '+' || v[0] == '-') { sign = v[0] == '-' ? -1 : 1; i = 1; }
  int hours = 0, mins = 0, digits = 0;
  while(i < (int)v.length() && isdigit(v[i])) { hours = hours * 10 + (v[i] - '0'); i++; digits++; }
  if(digits == 0 || digits > 2) return false;
  if(i < (int)v.length()) {
    if(v[i] == ':') {
      String m = v.substring(i + 1);
      if(m.length() != 2 || !isdigit(m[0]) || !isdigit(m[1])) return false;
      mins = m.toInt();
    }
    else if(v[i] == '.') {
      String f = v.substring(i);
      if(f == ".5") mins = 30; else if(f == ".75") mins = 45; else if(f == ".25") mins = 15; else return false;
    }
    else return false;
  }
  minutes = sign * (hours * 60 + mins);
  return minutes >= -12 * 60 && minutes <= 14 * 60 && mins < 60;
}

// Read SSID and PASSWORD from SETUP.INI in the root of the card.
// Spaces inside the values are kept (only those around them are removed);
// PASSWORD may be missing or empty for an open network.
// Optional: TIMEZONE (offset from UTC in standard time: +1, -5, +5:30) and
// DST (EU, US or NONE); they are kept in the EEPROM until changed.
int Config::loadSD() {
  SERIAL_ECHOLN("Going to load config from INI file");

  if(!sdcontrol.canWeTakeBus()) {
    SERIAL_ECHOLN("Marlin is controling the bus");
    return -1;
  }
  sdcontrol.takeBusControl();
  
  if(!dav.mountSD()) {
    SERIAL_ECHOLN("Initial SD failed");
    sdcontrol.relinquishBusControl();
    return -2;
  }

  File file = dav.fs().open("SETUP.INI", FILE_READ);
  if (!file) {
    SERIAL_ECHOLN("Open INI file failed");
    sdcontrol.relinquishBusControl();
    return -3;
  }

  int rst = 0;
  bool haveSsid = false;
  int tzMinutes = 9999, tzDst = -1;	// not set
  String buffer, sKEY, sValue, newSsid, newPsw;
  while (file.available()) { // check for EOF
    buffer = file.readStringUntil('\n');
    buffer.replace("\r", "");
    if(buffer.startsWith("\xEF\xBB\xBF")) buffer.remove(0, 3); // UTF-8 mark added by Notepad
    int iS = buffer.indexOf('='); // Get the seperator
    if(iS < 0) continue; // Bad or empty line
    sKEY = buffer.substring(0,iS);
    sKEY.trim();
    sValue = buffer.substring(iS+1);
    sValue.trim();
    if(sKEY.equalsIgnoreCase("SSID")) {
      SERIAL_ECHOLN("INI file : SSID found");
      if(sValue.length() == 0 || sValue.length() > WIFI_SSID_LEN) {
        SERIAL_ECHOLN("INI file : SSID empty or longer than 32 characters");
        rst = -4;
        goto FAIL;
      }
      newSsid = sValue;
      haveSsid = true;
    }
    else if(sKEY.equalsIgnoreCase("TIMEZONE")) {
      if(!parseTimeZone(sValue, tzMinutes)) {
        SERIAL_ECHOLN("INI file : TIMEZONE not valid (examples: +1, -5, +5:30)");
        tzMinutes = 9999;
      }
    }
    else if(sKEY.equalsIgnoreCase("DST")) {
      if(sValue.equalsIgnoreCase("EU")) tzDst = DST_EU;
      else if(sValue.equalsIgnoreCase("US")) tzDst = DST_US;
      else if(sValue.equalsIgnoreCase("NONE")) tzDst = DST_NONE;
      else SERIAL_ECHOLN("INI file : DST must be EU, US or NONE");
    }
    else if(sKEY.equalsIgnoreCase("PASSWORD")) {
      SERIAL_ECHOLN("INI file : PASSWORD found");
      if(sValue.length() > WIFI_PASSWD_LEN) {
        SERIAL_ECHOLN("INI file : PASSWORD longer than 64 characters");
        rst = -5;
        goto FAIL;
      }
      newPsw = sValue;
    }
  }
  // the time zone applies even if the WiFi lines are missing
  if(tzMinutes != 9999 || tzDst >= 0) {
    TZ_CONFIG_TYPE cur;
    EEPROM.begin(EEPROM_SIZE);
    EEPROM.get(TZ_EEPROM_ADDR, cur);
    EEPROM.end();
    bool saved = cur.magic == TZ_EEPROM_MAGIC;
    int m = tzMinutes != 9999 ? tzMinutes : (saved ? cur.minutes : TZ_DEFAULT_MINUTES);
    int d = tzDst >= 0 ? tzDst : (saved ? cur.dst : TZ_DEFAULT_DST);
    saveTimeZone(m, d);
  }
  if(!haveSsid) {
    SERIAL_ECHOLN("Please check your SSID in ini file");
    rst = -6;
    goto FAIL;
  }
  ssid(newSsid.c_str());
  password(newPsw.c_str());

  FAIL:
  file.close();
  sdcontrol.relinquishBusControl();
  return rst;
}

// Time zone saved in the EEPROM (default if none)
void Config::loadTimeZone() {
  TZ_CONFIG_TYPE tz;
  EEPROM.begin(EEPROM_SIZE);
  EEPROM.get(TZ_EEPROM_ADDR, tz);
  EEPROM.end();
  if(tz.magic == TZ_EEPROM_MAGIC && tz.dst <= DST_US && tz.minutes >= -12 * 60 && tz.minutes <= 14 * 60)
    tzSet(tz.minutes, (DstRule)tz.dst);
}

void Config::saveTimeZone(int minutes, unsigned char dst) {
  TZ_CONFIG_TYPE tz = { TZ_EEPROM_MAGIC, dst, (short)minutes }, cur;
  EEPROM.begin(EEPROM_SIZE);
  EEPROM.get(TZ_EEPROM_ADDR, cur);
  if(memcmp(&cur, &tz, sizeof(tz)) != 0)
    EEPROM.put(TZ_EEPROM_ADDR, tz);
  EEPROM.end();
  tzSet(minutes, (DstRule)dst);
  SERIAL_ECHO("Time zone (minutes from UTC): "); SERIAL_ECHO(minutes);
  SERIAL_ECHO(", summer time: "); SERIAL_ECHOLN(dst == DST_EU ? "EU" : dst == DST_US ? "US" : "none");
}

unsigned char Config::load() {
  loadTimeZone();

  // Try to get the config from ini file
  if(0 == loadSD())
  {
    return 1; // Return as connected before
  }

  SERIAL_ECHOLN("Going to load config from EEPROM");

  EEPROM.begin(EEPROM_SIZE);
  uint8_t *p = (uint8_t*)(&data);
  for (unsigned int i = 0; i < sizeof(data); i++)
  {
    *(p + i) = EEPROM.read(i);
  }
  EEPROM.end();

  if(data.flag != 1) {
    SERIAL_ECHOLN("We didn't connect the network before");
    return 0;
  }
  memcpy(_ssid, data.ssid, WIFI_SSID_LEN);
  _ssid[WIFI_SSID_LEN] = 0;
  memcpy(_psw, data.psw, WIFI_PASSWD_LEN);
  _psw[WIFI_PASSWD_LEN] = 0;
  SERIAL_ECHOLN("Going to use the old config to connect the network");
  return 1;
}

const char* Config::ssid() {
  return _ssid;
}

bool Config::ssid(const char* ssid) {
  if(ssid == NULL || strlen(ssid) > WIFI_SSID_LEN) return false;
  strcpy(_ssid, ssid);
  return true;
}

const char* Config::password() {
  return _psw;
}

bool Config::password(const char* password) {
  if(password == NULL || strlen(password) > WIFI_PASSWD_LEN) return false;
  strcpy(_psw, password);
  return true;
}

// Save SSID and password in the EEPROM, only if they changed (flash wear)
void Config::save() {
  data.flag = 1;
  memset(data.ssid, 0, sizeof(data.ssid));
  memset(data.psw, 0, sizeof(data.psw));
  memcpy(data.ssid, _ssid, strlen(_ssid));
  memcpy(data.psw, _psw, strlen(_psw));

  EEPROM.begin(EEPROM_SIZE);
  uint8_t *p = (uint8_t*)(&data);
  bool same = true;
  for (unsigned int i = 0; i < sizeof(data); i++)
    if(EEPROM.read(i) != p[i]) same = false;
  if(!same) {
    for (unsigned int i = 0; i < sizeof(data); i++)
      EEPROM.write(i, p[i]);
  }
  EEPROM.end(); // commits only if something was written
}

// Save to ip address to sdcard
int Config::save_ip(const char *ip) {
  SERIAL_ECHOLN("Going to save config to ip.gcode file");

  if(!sdcontrol.canWeTakeBus()) {
    SERIAL_ECHOLN("Marlin is controling the bus");
    return -1;
  }
  sdcontrol.takeBusControl();
  
  if(!dav.mountSD()) {
    SERIAL_ECHOLN("Initial SD failed");
    sdcontrol.relinquishBusControl();
    return -2;
  }

  // Remove the old file
  dav.fs().remove("ip.gcode");

  File file = dav.fs().open("ip.gcode", FILE_WRITE);
  if (!file) {
    SERIAL_ECHOLN("Open ip file failed");
    sdcontrol.relinquishBusControl();
    return -3;
  }

  // "M117 <ip>" shows the address on the printer's display
  char buf[24] = "M117 ";
  strncat(buf, ip, 15);
  strcat(buf, "\n");
  file.write(buf, strlen(buf));
  file.close();
  sdcontrol.relinquishBusControl();
  return 0;
}

Config config;
