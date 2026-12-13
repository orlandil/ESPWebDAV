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

// One line we normally drive: drive it low, then high, and read the pad back each time.
// A line that does not follow is being held by someone else (or shorted).
static String probeOne(const char *name, uint8_t pin) {
	pinMode(pin, INPUT);
	delayMicroseconds(20);
	int idle = digitalRead(pin);
	pinMode(pin, OUTPUT);
	digitalWrite(pin, LOW);
	delayMicroseconds(20);
	int low = digitalRead(pin);
	digitalWrite(pin, HIGH);
	delayMicroseconds(20);
	int high = digitalRead(pin);
	pinMode(pin, INPUT);
	String s = name;
	s += idle ? " idle high, " : " idle low, ";
	if(low == 0 && high == 1) s += "ok";
	else if(low == 1 && high == 1) s += "HELD HIGH by something else";
	else if(low == 0 && high == 0) s += "HELD LOW by something else";
	else s += "reads inverted";
	return s;
}

// Listen with every line released: how many times does each one change in 250 ms?
// The printer may talk to the card in native SD mode (clock + CMD line) without ever
// moving CS, which our interrupt watches: this shows it.
static String listenLines() {
	const uint8_t pins[4] = { SCLK_PIN, MOSI_PIN, MISO_PIN, SD_CS };
	const char *names[4] = { "CLK", "CMD/MOSI", "D0/MISO", "D3/CS" };
	uint32_t changes[4] = { 0, 0, 0, 0 };
	for(int i = 0; i < 4; i++) pinMode(pins[i], INPUT);
	delayMicroseconds(50);
	uint32_t last = GPI;
	unsigned long t0 = millis();
	while(millis() - t0 < 250) {
		uint32_t now = GPI;
		uint32_t diff = now ^ last;
		if(diff) {
			for(int i = 0; i < 4; i++)
				if(diff & (1UL << pins[i])) changes[i]++;
			last = now;
		}
	}
	String s = "changes in 250 ms with our lines released:";
	for(int i = 0; i < 4; i++) {
		s += " ";
		s += names[i];
		s += "=";
		s += changes[i];
	}
	return s;
}

String SDControl::probeLines() {
	String s = listenLines();
	s += "\nDrive test: ";
	s += probeOne("CS", SD_CS);
	s += "; ";
	s += probeOne("CLK", SCLK_PIN);
	s += "; ";
	s += probeOne("MOSI", MOSI_PIN);
	// MISO (card DAT0) is an input for us, but with CS high the card does not drive it:
	// test it like the others to see whether the printer (or the card reader chip) holds it
	pinMode(SD_CS, OUTPUT);
	digitalWrite(SD_CS, HIGH);
	s += "; ";
	s += probeOne("MISO", MISO_PIN);
	s += "; CS sense ";
	s += digitalRead(CS_SENSE) ? "high" : "low";
	s += "; supply ";
	s += String(ESP.getVcc() / 1000.0, 2);
	s += " V; printer activity count ";
	s += _extCount;
	takeBusControl();
	return s;
}
