#include <math.h>
float check(float x) { return sinf(x) + cosf(x) + tanf(x); }
float (*original)(float) = sinf;
