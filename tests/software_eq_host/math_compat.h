#pragma once
#include <math.h>
/* This workstation's TinyCC Win64 math header uses an unsupported x87 register
 * constraint for fabsf. Use the CRT double equivalent, preserving float output.
 * The production firmware still calls the native single-precision intrinsic. */
#ifdef __TINYC__
#define fabsf(value)       ((float)fabs((double)(value)))
#define expf(value)        ((float)exp((double)(value)))
#define powf(value, power) ((float)pow((double)(value), (double)(power)))
#endif
