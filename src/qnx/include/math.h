#ifndef QNX_MATH_H
#define QNX_MATH_H
double sin(double);
double pow(double, double);
double log10(double);
static inline double fabs(double v) { return v < 0 ? -v : v; }
#endif
