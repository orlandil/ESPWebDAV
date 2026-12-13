#ifndef _SD_CONTROL_H_
#define _SD_CONTROL_H_

#include <stdint.h>
#include <Arduino.h>

// After the other SPI master (printer) touches the card, keep off the bus this long
#define SPI_BLOCKOUT_PERIOD	20000UL

class SDControl {
public:
  SDControl() { }
  static void setup();
  static void takeBusControl();
  static void relinquishBusControl();
  static bool canWeTakeBus();
  // How many times the other master has selected the card since power-on:
  // when it changes, our cached view of the FAT is stale and the card must be remounted.
  static uint32_t externalCount() { return _extCount; }
  // Diagnosis after a failed mount: can we drive CS, CLK and MOSI both ways, or is
  // something else (the printer) holding them? Call with the bus taken; it is left taken.
  static String probeLines();

private:
  static void csFalling();
  static volatile uint32_t _extCount;
  static volatile unsigned long _lastExt;
  static volatile bool _weTookBus;
};

extern SDControl sdcontrol;

#endif
