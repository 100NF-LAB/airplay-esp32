#pragma once
#include "esp_err.h"

/* Called by the physical button's action worker, never by the sampling task. */
esp_err_t cube_factory_reset(void);
