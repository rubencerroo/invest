/* stats.h — estadística descriptiva robusta.
 *
 * Regla de oro de todo este directorio: NaN significa "no lo sé", y se propaga.
 * Nunca se sustituye por 0. Un ROIC desconocido y un ROIC del 0% son cosas
 * distintas, y confundirlas corrompe los rankings sin que nada avise.
 *
 * Las funciones nan* ignoran los ausentes y devuelven NaN si no queda nada. */
#ifndef INVEST_STATS_H
#define INVEST_STATS_H

#include <stdbool.h>
#include <stddef.h>

#define IS_NA(x)  ((x) != (x))
extern const double NA;

size_t nan_count(const double *x, size_t n);      /* cuántos valores válidos hay */

double nan_sum(const double *x, size_t n);
double nan_mean(const double *x, size_t n);
double nan_min(const double *x, size_t n);
double nan_max(const double *x, size_t n);

/* Desviación típica muestral (n-1). NaN si hay menos de 2 válidos. */
double nan_stdev(const double *x, size_t n);

/* Percentil por interpolación lineal, p en [0,1]. Ordena una copia en `scratch`
 * (debe tener sitio para n doubles). */
double nan_percentile(const double *x, size_t n, double p, double *scratch);
double nan_median(const double *x, size_t n, double *scratch);

/* Desviación absoluta mediana escalada a sigma (×1.4826). Robusta a colas:
 * es lo que usamos para normalizar métricas con outliers salvajes. */
double nan_mad(const double *x, size_t n, double *scratch);

/* Recorta a los percentiles [p, 1-p] IN-PLACE. Mata el efecto de los outliers
 * sin eliminar observaciones, que es lo que queremos en un ranking. */
void   winsorize(double *x, size_t n, double p, double *scratch);

/* Tasa compuesta anual entre dos valores separados por `years`.
 * NaN si el inicial no es positivo: un CAGR desde pérdidas no significa nada. */
double cagr(double first, double last, double years);

/* Regresión lineal simple y = a + b·x. Devuelve false si no hay datos suficientes.
 * r2 mide la consistencia: un crecimiento del 8% estable vale más que uno
 * medio del 12% con años de -30%. */
bool   linreg(const double *x, const double *y, size_t n,
              double *slope, double *intercept, double *r2);

/* Igual pero contra t = 0,1,2,... y sobre log(y): mide consistencia de
 * crecimiento. Ignora los y <= 0. */
bool   log_trend(const double *y, size_t n, double *growth_rate, double *r2);

#endif
