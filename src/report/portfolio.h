/* portfolio.h — informes de cartera: posiciones, resultado y riesgo. */
#ifndef INVEST_REPORT_PORTFOLIO_H
#define INVEST_REPORT_PORTFOLIO_H

#include "../analytics/cov.h"
#include "../portfolio/book.h"

void pf_print_positions(const Portfolio *pf);

/* Informe de riesgo: contribución al riesgo por posición, correlaciones,
 * concentración y exposición por sector y divisa. Necesita precios cargados
 * para todas las posiciones. */
Err pf_print_risk(Arena *a, Db *db, const Portfolio *pf, const char *benchmark);

void pf_print_tax_year(const TaxYear *t);

#endif
