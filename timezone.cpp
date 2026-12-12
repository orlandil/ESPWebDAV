#include <Arduino.h>
#include <SdFat.h>
#include "timezone.h"

static int stdOffsetSec = TZ_DEFAULT_MINUTES * 60;
static DstRule dstRule = TZ_DEFAULT_DST;

void tzSet(int offsetMinutes, DstRule dst) {
	stdOffsetSec = offsetMinutes * 60;
	dstRule = dst;
}

int tzStandardOffsetSec() {
	return stdOffsetSec;
}

// UTC time of 00:00 on day `day` of month `mon` (0-11); mktime works in UTC here (no TZ set)
static time_t dayUtc(int year, int mon, int day) {
	tm t = {};
	t.tm_year = year - 1900;
	t.tm_mon = mon;
	t.tm_mday = day;
	return mktime(&t);
}

static int weekday(time_t t) {
	return gmtime(&t)->tm_wday;
}

// 00:00 UTC of the last Sunday of a month
static time_t lastSunday(int year, int mon) {
	time_t last = dayUtc(year, mon + 1, 1) - 86400;	// last day of the month (mktime normalises month 12)
	return last - (time_t)weekday(last) * 86400;
}

// 00:00 UTC of the n-th Sunday (1-based) of a month
static time_t nthSunday(int year, int mon, int n) {
	time_t first = dayUtc(year, mon, 1);
	int wd = weekday(first);
	return first + (time_t)(((7 - wd) % 7) + 7 * (n - 1)) * 86400;
}

long tzLocalOffset(time_t utc) {
	long off = stdOffsetSec;
	if(dstRule == DST_NONE)
		return off;
	int y = gmtime(&utc)->tm_year + 1900;
	time_t start, end;
	if(dstRule == DST_EU) {
		// last Sunday of March to last Sunday of October, at 01:00 UTC
		start = lastSunday(y, 2) + 3600;
		end = lastSunday(y, 9) + 3600;
	}
	else {
		// second Sunday of March to first Sunday of November, at 02:00 local time
		start = nthSunday(y, 2, 2) + 7200 - stdOffsetSec;
		end = nthSunday(y, 10, 1) + 7200 - (stdOffsetSec + 3600);
	}
	if(utc >= start && utc < end)
		off += 3600;
	return off;
}

// Called by SdFat when it creates or modifies a file
static void fatDateTime(uint16_t* date, uint16_t* tim) {
	time_t now = time(nullptr);
	if(now < 1600000000) {	// clock not set yet
		*date = FAT_DEFAULT_DATE;
		*tim = 0;
		return;
	}
	now += tzLocalOffset(now);
	tm *t = gmtime(&now);
	*date = FAT_DATE(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
	*tim = FAT_TIME(t->tm_hour, t->tm_min, t->tm_sec);
}

void fatTimeSetup() {
	configTime(0, 0, "pool.ntp.org", "time.google.com");
	SdFile::dateTimeCallback(fatDateTime);
}
