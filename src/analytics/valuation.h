/* valuation.h — múltiplos y valoración intrínseca.
 *
 * Sobre el DCF, y esto condiciona el diseño: es tan sensible a `g` y `WACC`
 * que un cambio de g del 2% al 3% mueve el valor un 25%. Dar "vale 142,37 €"
 * transmite una precisión que no existe.
 *
 * Por eso la función principal aquí es el REVERSE DCF: en vez de preguntar
 * cuánto vale, pregunta qué crecimiento está descontando el precio actual.
 * Eso sí es una afirmación falsable ("el mercado espera un 9% anual durante
 * 10 años; ¿te lo crees?") y es lo que el informe debe enseñar. */
#ifndef INVEST_VALUATION_H
#define INVEST_VALUATION_H

#include <stdbool.h>
#include "fundamentals.h"

typedef struct {
    double price;
    double shares;            /* diluidas; si no, en circulación */
    double market_cap;
    double enterprise_value;  /* cap + deuda + minoritarios - caja */

    /* Múltiplos. NaN donde el denominador no tiene sentido (p.ej. P/E con
     * pérdidas): devolver un número negativo ahí sería peor que no dar nada. */
    double pe, pe_diluted, ev_ebit, ev_ebitda, ev_sales, ev_fcf;
    double pb, ps, fcf_yield, earnings_yield, dividend_yield, shareholder_yield;
} Valuation;

/* `p` normalmente será el TTM. `m` son sus métricas ya calculadas. */
void val_compute(const FinPeriod *p, const FinMetrics *m,
                 double price, Valuation *out);

/* --- Reverse DCF --------------------------------------------------------- */
typedef struct {
    double implied_growth;    /* tasa anual de FCF que justifica el precio */
    double wacc, terminal_growth;
    int    years;
    bool   converged;
} ReverseDcf;

/* Resuelve por bisección la tasa de crecimiento que iguala el valor presente
 * al precio de mercado. Rango de búsqueda [-30%, +60%] anual. */
void val_reverse_dcf(double market_cap, double fcf_base,
                     double wacc, double terminal_growth, int years,
                     ReverseDcf *out);

/* DCF directo, para el análisis de sensibilidad. Devuelve el valor del equity. */
double val_dcf(double fcf_base, double growth, double wacc,
               double terminal_growth, int years, double net_debt);

#endif
