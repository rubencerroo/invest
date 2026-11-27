/* rebalance.h — informe del plan de rebalanceo. */
#ifndef INVEST_REPORT_REBALANCE_H
#define INVEST_REPORT_REBALANCE_H

#include "../model/optimize.h"
#include "../model/rules.h"

void rb_print_plan(const RebalancePlan *plan, const RebalanceRules *r,
                   OptMethod method, Cents new_cash, Date as_of);

/* Comparativa de métodos de asignación sobre el mismo universo. Se muestra
 * siempre porque 1/N es difícil de batir y conviene verlo, no creerlo. */
void rb_print_method_comparison(Arena *a, const CovMatrix *cov,
                                const char **tickers, size_t n,
                                const double *expected, const int *sector,
                                const OptConstraints *c);

#endif
