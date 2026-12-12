#ifndef _TIMEZONE_H_
#define _TIMEZONE_H_

#include <time.h>
#include <stdint.h>

// Summer time rules
enum DstRule : uint8_t { DST_NONE = 0, DST_EU = 1, DST_US = 2 };

// Default zone when SETUP.INI does not set one: Central Europe (UTC+1, EU summer time)
#define TZ_DEFAULT_MINUTES	60
#define TZ_DEFAULT_DST		DST_EU

// Zone of the FAT timestamps (FAT stores local time; NTP and WebDAV use UTC)
void tzSet(int offsetMinutes, DstRule dst);
int tzStandardOffsetSec();
// Seconds to add to UTC to get local time at that moment
long tzLocalOffset(time_t utc);
// Start NTP and give SdFat the time for new and modified files
void fatTimeSetup();

#endif
