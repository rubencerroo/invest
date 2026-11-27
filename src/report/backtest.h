/* backtest.h — informe de backtest y batería de robustez. */
#ifndef INVEST_REPORT_BACKTEST_H
#define INVEST_REPORT_BACKTEST_H

#include "../backtest/engine.h"

/* `db` puede ser NULL; si se pasa, guarda el veredicto para que las
 * recomendaciones lo puedan citar. */
void bt_print_result(Arena *a, Db *db, const BacktestConfig *cfg,
                     const BacktestResult *r, int trials);

/* Batería de robustez. Cada prueba intenta MATAR la estrategia; si sobrevive a
 * todas, quizá haya algo. Ninguna de ellas puede demostrar que funciona. */
Err bt_run_robustness(Arena *a, Db *db, const BacktestConfig *base,
                      const char *benchmark, double base_cagr);

#endif
