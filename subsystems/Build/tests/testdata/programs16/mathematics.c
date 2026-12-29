/* switches: /AM /G2s /Oxs; /AL /G2s /Ox /FPi87; /AS /G0s /Ox /FPi; /AL /G3s /Ox /FPa */
/* The functions of the mathematics that work on the 8087's stack. */
double sqrt(double), fabs(double), sin(double), cos(double), atan2(double, double), atan(double), log(double), log10(double), fmod(double, double), tan(double);
#pragma intrinsic(sqrt, fabs, sin, cos, atan2, atan, log, log10, fmod, tan)
unsigned results[60];
int n;
double d = 6.25, e = -2.0;
void put(double x) { union { double d; unsigned w[4]; } a; a.d = x; results[n++] = a.w[2]; results[n++] = a.w[3]; }
double next(void) { return d += 1; }
void _far start(void)
{
    put(sqrt(d)); put(fabs(e)); put(sin(d)); put(cos(e)); put(atan2(d, e)); put(atan2(e, d)); put(atan(d)); put(log(d)); put(log10(d)); put(fmod(d, 1.5)); put(tan(0.5));
    put(1 + sqrt(d) * fabs(e - d)); put(sqrt(next()) - fmod(next(), next())); put(sqrt(sqrt(16.0)));
}
