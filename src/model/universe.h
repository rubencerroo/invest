/* universe.h — construcción del universo y filtros duros.
 *
 * Los filtros son BINARIOS y se aplican ANTES de puntuar. Su papel no es
 * encontrar buenas empresas sino descartar las que no deberían llegar siquiera
 * a compararse: ilíquidas, sin historia, en riesgo de quiebra, o con una
 * contabilidad que el modelo general no sabe leer (bancos, REIT). */
#ifndef INVEST_UNIVERSE_H
#define INVEST_UNIVERSE_H

#include "../model/factor.h"
#include "../data/db.h"

typedef struct {
    double min_market_cap;      /* en la divisa del instrumento */
    double min_dollar_volume;   /* volumen medio diario en dinero */
    int    min_years_history;
    double min_price;
    double min_altman_z;
    double min_interest_coverage;
    int    max_filing_age_days; /* datos rancios = empresa que dejó de reportar */
    bool   exclude_own_model;   /* bancos, aseguradoras, REIT */
} UniverseFilters;

void universe_default_filters(UniverseFilters *f);

/* Motivo por el que un candidato queda fuera. */
typedef enum {
    REJ_NONE = 0, REJ_NO_PRICE, REJ_NO_FUNDAMENTALS, REJ_MARKET_CAP,
    REJ_LIQUIDITY, REJ_HISTORY, REJ_PRICE, REJ_ALTMAN, REJ_COVERAGE,
    REJ_STALE, REJ_SECTOR_MODEL, REJ_CFO, REJ_IS_ETF, REJ__COUNT
} RejectReason;

const char *universe_reject_name(RejectReason r);

typedef struct {
    Candidate   *cand;      size_t n_cand;    /* los que pasan */
    size_t       n_rejected;
    size_t       n_evaluated;
    size_t       by_reason[REJ__COUNT];
} Universe;

/* Recorre todos los instrumentos de la base, arma su Candidate respetando el
 * point-in-time de `as_of` y aplica los filtros. */
Err universe_build(Arena *a, Db *db, Date as_of, const UniverseFilters *f,
                   const char *benchmark_ticker, Universe *out);

#endif
