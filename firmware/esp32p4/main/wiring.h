#pragma once
#include "board_profile.h"
/* Checks the radio wires before the SPI driver takes them; prints plain-word
 * results. Returns 0 when the radio answered GetVersion. */
int wiring_probe(const board_profile *p);
/* Reports every free GPIO that something outside the P4 drives. */
void wiring_scan(void);
