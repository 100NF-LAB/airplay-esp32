#pragma once

#include <string.h>

#define mbedtls_platform_zeroize(data, size) memset(data, 0, size)
