/* screen.h — informe del screener: universo, filtros, ranking y desglose. */
#ifndef INVEST_SCREEN_H
#define INVEST_SCREEN_H

#include "../model/factor.h"
#include "../model/universe.h"

/* Imprime el resumen del universo y el top `top` por score.
 * `explain` añade el desglose de sub-scores de cada candidato. */
void screen_print(const Universe *u, const FactorScore *fs,
                  const FactorWeights *w, int top, bool explain, Date as_of);

/* Desglose completo de un candidato concreto, para 'invest score TICKER'. */
void screen_explain_one(const Candidate *c, const FactorScore *f);

#endif
