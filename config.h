#ifndef _CONFIG_H_
#define _CONFIG_H_

#include <stdio.h>
#include <string.h>

#define WIFI_SSID_LEN 32
#define WIFI_PASSWD_LEN 64

#define EEPROM_SIZE 512

// Layout saved in the EEPROM: do not change it (a 32-character SSID or a
// 64-character password fill their field with no terminating zero)
typedef struct config_type
{
  unsigned char flag; // Was saved before?
  char ssid[32];
  char psw[64];
}CONFIG_TYPE;

// Time zone, saved after the WiFi data (at TZ_EEPROM_ADDR) when SETUP.INI sets it
#define TZ_EEPROM_ADDR 128
#define TZ_EEPROM_MAGIC 0xA5
typedef struct tz_config_type
{
  unsigned char magic;
  unsigned char dst;      // DstRule
  short minutes;          // offset from UTC, standard time
}TZ_CONFIG_TYPE;

class Config	{
public:
  int loadSD();
	unsigned char load();
  const char* ssid();
  bool ssid(const char* ssid);
  const char* password();
  bool password(const char* password);
  void save();
  int save_ip(const char *ip);

protected:
  void loadTimeZone();
  void saveTimeZone(int minutes, unsigned char dst);
  CONFIG_TYPE data;
  // the same, always zero-terminated
  char _ssid[WIFI_SSID_LEN + 1];
  char _psw[WIFI_PASSWD_LEN + 1];
};

extern Config config;

#endif
