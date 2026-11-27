/* cov.h — matriz de covarianzas y descomposición del riesgo de cartera.
 *
 * El problema: con N activos hay N(N+1)/2 parámetros que estimar. Para N=30 son
 * 465 con quizá 750 observaciones útiles. La matriz muestral resultante es
 * ruidosa y casi singular, y cualquier optimizador que la invierta amplifica
 * ese ruido hasta producir carteras absurdas.
 *
 * Solución implementada: shrinkage de Ledoit-Wolf hacia una matriz objetivo de
 * correlación media constante. La intensidad óptima tiene fórmula cerrada. No
 * es un parche: es la diferencia entre una cartera optimizada utilizable y una
 * que apuesta todo a tres valores por un error de estimación. */
#ifndef INVEST_COV_H
#define INVEST_COV_H

#include <stdbool.h>
#include <stddef.h>
#include "../core/mem.h"
#include "risk.h"

typedef struct {
    size_t  n;
    double *m;          /* n x n, fila mayor */
    double *vol;        /* volatilidad anualizada de cada activo */
    double  shrinkage;  /* delta aplicado, 0 = muestral pura */
    size_t  obs;        /* observaciones solapadas usadas */
    size_t  obs_available;  /* cuántas había antes de aplicar la ventana */
} CovMatrix;

static inline double cov_at(const CovMatrix *c, size_t i, size_t j)
{
    return c->m[i * c->n + j];
}

/* Ventana por defecto para estimar covarianzas: 3 años de sesiones.
 *
 * No es arbitrario ni es pereza. Usar toda la historia disponible suena
 * prudente y es justo lo contrario: las correlaciones de hace veinte años no
 * describen la cartera de hoy (las empresas cambian de negocio, de deuda y de
 * sector), y meterlas diluye la señal reciente. Tres años equilibra tener
 * muestra suficiente con que siga siendo la misma empresa. */
#define COV_DEFAULT_LOOKBACK 756

/* Construye la covarianza (anualizada) a partir de N series alineándolas por
 * fecha. `shrink` activa Ledoit-Wolf. `lookback` limita a las N observaciones
 * comunes más recientes (0 = todas). Necesita al menos 60 fechas comunes. */
Err cov_build(Arena *a, const RetSeries *series, size_t n, bool shrink,
              size_t lookback, CovMatrix *out);

/* Correlación derivada de la covarianza. */
double cov_corr(const CovMatrix *c, size_t i, size_t j);

/* Volatilidad anualizada de la cartera: sqrt(wT S w). */
double cov_portfolio_vol(const CovMatrix *c, const double *w);

/* Descomposición del riesgo. Es la tabla más valiosa del informe: enseña que
 * una posición del 6% puede aportar el 20% del riesgo total, algo que un
 * particular nunca calcula y que sí cambia decisiones. */
typedef struct {
    double *mcr;        /* contribución marginal: d(sigma_p)/d(w_i) */
    double *ctr;        /* contribución absoluta: w_i * mcr_i; suman sigma_p */
    double *pct;        /* porcentaje del riesgo total */
    double  port_vol;
    double  diversification_ratio;  /* (sum w_i sigma_i) / sigma_p; 1 = ninguna */
    double  effective_n;            /* 1 / sum(w^2): posiciones efectivas */
    double  vol_if_stressed;        /* con todas las correlaciones a 0,8 */
} RiskDecomp;

Err cov_risk_decomp(Arena *a, const CovMatrix *c, const double *w, RiskDecomp *out);

/* Comprueba que la matriz es semidefinida positiva vía Cholesky. Una matriz
 * que no lo sea implica una "cartera de varianza negativa": imposible, y señal
 * de que la estimación está rota. */
bool cov_is_psd(Arena *a, const CovMatrix *c);

#endif
