#include <math.h>
#ifdef sinf
#error native sinf must not be redirected
#endif
float check(float x) { return sinf(x) + cosf(x) + tanf(x); }
float (*original)(float) = sinf;
