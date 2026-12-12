#include <ESP8266WiFi.h>
#include "sdControl.h"
#include "pins.h"

volatile uint32_t SDControl::_extCount = 0;
volatile unsigned long SDControl::_lastExt = 0;
volatile bool SDControl::_weTookBus = false;

// In IRAM: it may fire while the flash is being written (firmware update, EEPROM),
// when code in flash cannot run
void ICACHE_RAM_ATTR SDControl::csFalling() {
	if(!_weTookBus) {
		_lastExt = millis();
		_extCount++;
	}
}

void SDControl::setup() {
  // ----- GPIO -------
	// Detect when other master uses SPI bus
	pinMode(CS_SENSE, INPUT);
	attachInterrupt(CS_SENSE, csFalling, FALLING);

	// wait for other master to assert SPI bus first
	delay(SPI_BLOCKOUT_PERIOD);
}

// ------------------------
void SDControl::takeBusControl()	{
// ------------------------
	_weTookBus = true;
	pinMode(MISO_PIN, SPECIAL);	
	pinMode(MOSI_PIN, SPECIAL);	
	pinMode(SCLK_PIN, SPECIAL);	
	pinMode(SD_CS, OUTPUT);
}

// ------------------------
void SDControl::relinquishBusControl()	{
// ------------------------
	pinMode(MISO_PIN, INPUT);	
	pinMode(MOSI_PIN, INPUT);	
	pinMode(SCLK_PIN, INPUT);	
	pinMode(SD_CS, INPUT);
	_weTookBus = false;
}

// True when the other master has been quiet for SPI_BLOCKOUT_PERIOD
// (time difference: safe across the millis() wrap after 49 days)
bool SDControl::canWeTakeBus() {
	if(_extCount == 0) return true;
	return millis() - _lastExt >= SPI_BLOCKOUT_PERIOD;
}
