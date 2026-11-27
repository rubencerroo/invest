/* optimize.h — asignación de pesos.
 *
 * Orden de aparición deliberado, de simple a sofisticado, porque el resultado
 * de la literatura es incómodo: **1/N es muy difícil de batir out-of-sample**
 * (DeMiguel, Garlappi & Uppal, 2009). Markowitz es un "maximizador de errores
 * de estimación": pequeños errores en los retornos esperados producen carteras
 * extremas. Por eso aquí:
 *
 *   - 1/N es el baseline contra el que todo lo demás tiene que demostrar algo.
 *   - Los métodos que sólo necesitan volatilidades (inverse-vol) van antes que
 *     los que necesitan correlaciones, porque las volatilidades son estables y
 *     las correlaciones ruidosas.
 *   - HRP evita invertir la matriz de covarianzas, que es justo la operación
 *     que amplifica el ruido en Markowitz.
 *
 * Todos devuelven pesos que suman 1 y respetan las restricciones de caja. */
#ifndef INVEST_OPTIMIZE_H
#define INVEST_OPTIMIZE_H

#include "../analytics/cov.h"

typedef enum {
    OPT_EQUAL = 0,    /* 1/N: el baseline honesto */
    OPT_INVVOL,       /* proporcional a 1/sigma; ignora correlaciones */
    OPT_RISKPARITY,   /* misma contribución al riesgo de cada posición */
    OPT_MARKOWITZ,    /* media-varianza con restricciones */
    OPT_HRP,          /* Hierarchical Risk Parity (López de Prado, 2016) */
    OPT__COUNT
} OptMethod;

const char *opt_method_name(OptMethod m);
OptMethod   opt_method_parse(const char *s);

typedef struct {
    double max_weight;        /* límite por posición; 0 = sin límite */
    double min_weight;        /* por debajo, la posición no merece la pena */
    double max_sector_weight;
    double risk_aversion;     /* lambda de Markowitz */
    int    max_iter;
} OptConstraints;

void opt_default_constraints(OptConstraints *c);

/* `expected` son retornos esperados relativos (el score normalizado), sólo lo
 * usa Markowitz; puede ser NULL. `sector` es un id por activo para el límite
 * sectorial; puede ser NULL. */
Err opt_weights(Arena *a, OptMethod m, const CovMatrix *cov,
                const double *expected, const int *sector,
                const OptConstraints *c, double *w_out);

/* Aplica límites por posición y por sector redistribuyendo el exceso.
 * Se expone porque todos los métodos terminan pasando por aquí. */
Err opt_apply_constraints(double *w, size_t n, const int *sector,
                          const OptConstraints *c);

/* --- Clustering jerárquico, usado por HRP --------------------------------- */

/* Distancia de correlación: d_ij = sqrt(0.5 * (1 - rho_ij)).
 * Es una métrica de verdad (cumple la desigualdad triangular), lo que permite
 * usar clustering estándar sobre ella. */
Err cluster_order(Arena *a, const CovMatrix *cov, size_t *order_out);

#endif
