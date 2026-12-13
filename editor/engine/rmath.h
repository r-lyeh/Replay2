// rmath.h: deterministic math: the same bits on every OS, compiler and CPU (fdlibm: editor/engine/rmath.c).
// The C library's sin, exp, pow... are free to differ in their last bit (glibc, MSVC, Apple do), and a simulation
// run over thousands of steps (boids, bullets, a sound, a replay, netplay) turns one bit into another outcome.
// sqrt, floor, ceil, fmod, round, fabs are exact in IEEE arithmetic: the C library's are fine.
// Within 1 ulp of the exact result (fdlibm's own bound); NaNs and infinities as C99 says.
#pragma once
#if defined(_MSC_VER) && !defined(__clang__)
#pragma fp_contract(off)                  // (a * b + c stays two roundings in the files that include this)
#elif defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

#ifdef __cplusplus
extern "C" {
#endif
double rp_sin(double x);
double rp_cos(double x);
double rp_tan(double x);
double rp_atan(double x);
double rp_atan2(double y, double x);
double rp_exp(double x);
double rp_log(double x);
double rp_pow(double x, double y);
#ifdef __cplusplus
}
#endif
