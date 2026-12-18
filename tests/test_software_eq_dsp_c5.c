/* Run the same response, headroom, isolation and transition checks on the
 * software implementation used by ESP32-C5's single RISC-V core. */
#define CONFIG_IDF_TARGET_ESP32C5 1
#include "test_software_eq_dsp.c"
