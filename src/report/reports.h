/* reports.h — informes HTML de cada vista del sistema.
 *
 * Reutilizan exactamente los mismos cálculos que la salida de terminal: no hay
 * dos implementaciones de nada. Si un número sale distinto en el HTML y en la
 * consola, es un bug, no una variante. */
#ifndef INVEST_REPORTS_H
#define INVEST_REPORTS_H

#include "../backtest/engine.h"
#include "../model/advice.h"
#include "../model/holdings.h"
#include "../model/plan.h"
#include "../model/rules.h"
#include "../portfolio/book.h"
#include "ficha.h"
#include "screen.h"

Err report_ficha_html(Arena *a, const Ficha *f, const char *path);

Err report_screen_html(Arena *a, const Universe *u, const FactorScore *fs,
                       const FactorWeights *w, int top, Date as_of,
                       const char *path);

Err report_portfolio_html(Arena *a, Db *db, const Portfolio *pf, const char *path);

Err report_backtest_html(Arena *a, const BacktestConfig *cfg,
                         const BacktestResult *r, int trials, const char *path);

Err report_advice_html(Arena *a, const AdviceReport *ar, Cents new_cash,
                       const char *path);

/* La pagina unica: lo que ya tienes (con veredicto por posicion) y lo que
 * podrias comprar, en un solo documento. Es la interfaz principal del sistema:
 * la ventana nativa calcula, esto presenta. */
Err report_dashboard_html(Arena *a, const HoldingsReview *hr,
                          const AdviceReport *ar, const PurchasePlan *pp,
                          Cents cash, const char *path);

Err report_rebalance_html(Arena *a, const RebalancePlan *plan,
                          const RebalanceRules *rules, OptMethod method,
                          Cents new_cash, Date as_of, const char *path);

#endif
