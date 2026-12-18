#pragma once
#include "board_profile.h"

/* Radio A uses SPI2 and the saved "profile"; radio B (CONFIG_LRIQ_RADIO_B)
 * uses SPI3 and "profile_b". Both live in the "board" NVS namespace. */
#define BOARD_RADIOS 2

int board_load(void);                         /* radio A's result */
int board_status(int radio);                  /* load result; ESP_ERR_NOT_SUPPORTED when absent */
const board_profile *board_active(void);      /* radio A */
const board_profile *board_active_n(int radio);
/* `board` shows and edits the profile of this radio (follows `radio a|b`). */
void board_edit_select(int radio);
int board_command(int argc, char **argv);
