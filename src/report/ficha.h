/* ficha.h — informe completo de una empresa: el entregable de la fase 1.
 *
 * Muestra el porqué, no sólo el qué. Cada número lleva su contexto (serie
 * histórica, tendencia) para que se pueda discutir en vez de obedecer. */
#ifndef INVEST_FICHA_H
#define INVEST_FICHA_H

#include "../analytics/fundamentals.h"
#include "../analytics/scores.h"
#include "../analytics/valuation.h"
#include "../data/db.h"

typedef struct {
    Instrument inst;
    Date       as_of;
    double     price;
    Date       price_date;

    Fin        fin;
    FinMetrics m_ttm, m_ann, m_prev;
    FinGrowth  growth;
    Valuation  val;
    Piotroski  piotroski;
    Altman     altman;
    Beneish    beneish;
    MagicFormula magic;
    ReverseDcf rdcf;

    bool has_price, has_ttm, has_ann;
} Ficha;

/* Reúne todo lo necesario respetando el point-in-time de `as_of`. */
Err ficha_build(Arena *a, Db *db, const char *ticker, Date as_of, Ficha *out);

/* Vuelca la ficha en texto a stdout. */
void ficha_print(const Ficha *f);

#endif
