#pragma once

/**
 * System power-save when the external BP1048 SoC is powered off.
 * Stops AirPlay + WiFi (and status LED); leave brings WiFi back so the
 * network monitor can restart AirPlay once connected.
 */
void system_power_save_enter(void);
void system_power_save_leave(void);
