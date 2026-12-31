#ifndef KX_MATH_H
#define KX_MATH_H
static inline double fabs(double v) { return v < 0 ? -v : v; }
double floor(double v);
double sqrt(double v);
float sqrtf(float v);
_Float16 sqrtf16(_Float16 v);
#endif
