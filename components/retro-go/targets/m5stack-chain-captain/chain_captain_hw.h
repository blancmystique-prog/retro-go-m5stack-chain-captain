#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "rg_input.h"

void m5_chain_captain_board_init(void);
void m5_chain_captain_set_backlight(float level_0_to_1);
void m5_chain_captain_audio_enable(void);
bool m5_chain_captain_read_battery(rg_battery_t *out);
void m5_chain_captain_storage_first_boot(void);
void m5_chain_captain_input_init(void);
uint32_t m5_chain_captain_read_chain_keys(void);
void m5_chain_captain_power_off(void);
