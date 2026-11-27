#include "universe.h"
#include "../analytics/stats.h"
#include "../core/log.h"
#include "../core/vec.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

void universe_default_filters(UniverseFilters *f)
{
    memset(f, 0, sizeof *f);
    f->min_market_cap        = 1e9;     /* 1.000 M: por debajo, poca cobertura y mucho ruido */
    f->min_dollar_volume     = 2e6;     /* que puedas entrar y salir sin mover el precio */
    f->min_years_history     = 5;       /* sin historia no hay tendencia que medir */
    f->min_price             = 1.0;     /* fuera penny stocks */
    f->min_altman_z          = 1.81;    /* zona de riesgo de quiebra */
    f->min_interest_coverage = 1.5;
    f->max_filing_age_days   = 270;     /* nueve meses sin publicar = algo pasa */
    f->exclude_own_model     = true;
}

static const char *const k_rej[REJ__COUNT] = {
    "-", "sin precio", "sin fundamentales", "capitalizacion",
    "liquidez", "historia corta", "precio bajo", "Altman Z",
    "cobertura intereses", "datos rancios", "sector con modelo propio",
    "CFO negativo", "es un ETF"
};

const char *universe_reject_name(RejectReason r)
{
    return (r >= 0 && r < REJ__COUNT) ? k_rej[r] : "?";
}

/* Estabilidad del margen operativo: desviación típica de los últimos años,
 * invertida. Un margen del 12% estable vale más que uno que oscila 5-25%. */
static double margin_stability(const Fin *fin)
{
    if (fin->n_ann < 4) return NA;
    size_t n = fin->n_ann > 8 ? 8 : fin->n_ann;
    double buf[8];
    size_t k = 0;
    for (size_t i = fin->n_ann - n; i < fin->n_ann; i++) {
        const FinPeriod *p = &fin->ann[i];
        buf[k++] = (!IS_NA(p->ebit) && !IS_NA(p->revenue) && p->revenue > 0)
                 ? p->ebit / p->revenue : NA;
    }
    double sd = nan_stdev(buf, k);
    if (IS_NA(sd)) return NA;
    return -sd;              /* mayor es mejor: menos dispersión */
}

typedef struct {
    Arena *a;
    Db *db;
    Date as_of;
    const UniverseFilters *f;
    const RetSeries *bench;
    VEC(Candidate) cand;
    size_t n_evaluated;
    size_t by_reason[REJ__COUNT];
    Err err;
} BuildCtx;

static RejectReason build_one(BuildCtx *ctx, const Instrument *in, Candidate *c)
{
    memset(c, 0, sizeof *c);
    double *all = (double *)c;
    (void)all;
    /* Todos los double a NaN: lo que no se pueda calcular queda "no lo sé". */
    c->price = c->market_cap = c->enterprise_value = c->dollar_volume = NA;
    c->ev_ebit = c->ev_fcf = c->ev_sales = c->pb = NA;
    c->fcf_yield = c->earnings_yield = c->shareholder_yield = NA;
    c->roic = c->gross_profitability = c->fcf_margin = c->oper_margin = NA;
    c->accruals = c->net_debt_ebitda = c->interest_coverage = c->margin_stability = NA;
    c->mom_12_1 = c->mom_6_1 = c->from_52w_high = NA;
    c->volatility = c->beta = c->max_drawdown_3y = NA;
    c->revenue_cagr_5 = c->fcf_cagr_5 = c->growth_consistency = NA;
    c->m_score = c->altman_z = c->dilution_1y = NA;
    c->f_score = -1;

    snprintf(c->ticker, sizeof c->ticker, "%s", in->ticker);
    snprintf(c->name, sizeof c->name, "%s", in->name);
    c->instrument_id = in->id;
    c->sector = sector_from_name(in->sector);

    /* Un ETF se descarta ANTES de mirar nada mas. No es que le falten datos:
     * es que no los tendra nunca. Un fondo no publica ROIC. */
    if (in->kind[0] == 'e')
        return REJ_IS_ETF;

    if (ctx->f->exclude_own_model && sector_needs_own_model(c->sector))
        return REJ_SECTOR_MODEL;

    /* ---- precios ---- */
    Bar *bars = NULL;
    size_t nb = 0;
    if (db_price_load(ctx->db, ctx->a, in->id, 0, ctx->as_of, &bars, &nb) != OK || nb < 60)
        return REJ_NO_PRICE;

    RetSeries rs;
    bool adjusted = true;
    if (ret_build(ctx->a, bars, nb, &rs, &adjusted) != OK) return REJ_NO_PRICE;
    if (!adjusted)
        LOG_D("%s: sin precio ajustado, momentum y volatilidad seran sesgados", in->ticker);

    c->price = rs.px[rs.n - 1];
    c->last_price_date = rs.d[rs.n - 1];
    c->has_price = true;
    c->years_history = (int)(date_diff_days(rs.d[rs.n - 1], rs.d[0]) / 365);
    c->dollar_volume = risk_avg_dollar_volume(bars, nb, 60);

    if (c->price < ctx->f->min_price) return REJ_PRICE;
    if (c->years_history < ctx->f->min_years_history) return REJ_HISTORY;
    if (!IS_NA(c->dollar_volume) && c->dollar_volume < ctx->f->min_dollar_volume)
        return REJ_LIQUIDITY;

    c->volatility     = risk_volatility(&rs, 252);
    c->beta           = ctx->bench ? risk_beta(&rs, ctx->bench, true) : NA;
    c->mom_12_1       = risk_momentum_12_1(&rs);
    c->mom_6_1        = risk_return_window(&rs, 126, 21);
    c->from_52w_high  = risk_from_52w_high(&rs);

    Drawdown dd;
    risk_max_drawdown(&rs, &dd);
    c->max_drawdown_3y = dd.max_dd;

    /* ---- fundamentales ---- */
    Fin fin;
    if (fin_load(ctx->a, ctx->db, in->id, ctx->as_of, &fin) != OK) return REJ_NO_FUNDAMENTALS;
    if (fin.n_ann == 0) return REJ_NO_FUNDAMENTALS;
    c->has_fundamentals = true;

    const FinPeriod *cur  = &fin.ann[fin.n_ann - 1];
    const FinPeriod *prev = fin.n_ann >= 2 ? &fin.ann[fin.n_ann - 2] : NULL;
    const FinPeriod *base = fin_base(&fin, NULL);
    if (!base) return REJ_NO_FUNDAMENTALS;
    c->last_filed = base->filed;

    Date ref = ctx->as_of ? ctx->as_of : date_today();
    if (date_diff_days(ref, c->last_filed) > ctx->f->max_filing_age_days)
        return REJ_STALE;

    FinMetrics m;
    fin_metrics(base, prev, &m);

    /* CFO negativo sostenido: el negocio no genera caja. */
    int cfo_neg = 0, cfo_seen = 0;
    for (size_t i = fin.n_ann > 3 ? fin.n_ann - 3 : 0; i < fin.n_ann; i++) {
        if (IS_NA(fin.ann[i].cfo)) continue;
        cfo_seen++;
        if (fin.ann[i].cfo <= 0) cfo_neg++;
    }
    if (cfo_seen >= 2 && cfo_neg > cfo_seen / 2) return REJ_CFO;

    Valuation v;
    val_compute(base, &m, c->price, &v);
    c->market_cap = v.market_cap;
    c->enterprise_value = v.enterprise_value;
    if (IS_NA(c->market_cap)) return REJ_NO_FUNDAMENTALS;
    if (c->market_cap < ctx->f->min_market_cap) return REJ_MARKET_CAP;

    c->ev_ebit = v.ev_ebit;  c->ev_fcf = v.ev_fcf;  c->ev_sales = v.ev_sales;
    c->pb = v.pb;
    c->fcf_yield = v.fcf_yield;
    c->earnings_yield = v.earnings_yield;
    c->shareholder_yield = v.shareholder_yield;

    c->roic = m.roic;
    c->gross_profitability = m.gross_profitability;
    c->fcf_margin = m.fcf_margin;
    c->oper_margin = m.oper_margin;
    c->accruals = m.accruals;
    c->net_debt_ebitda = m.net_debt_ebitda;
    c->interest_coverage = m.interest_coverage;
    c->margin_stability = margin_stability(&fin);
    c->dilution_1y = m.dilution_1y;

    FinGrowth g;
    fin_growth(&fin, &g);
    c->revenue_cagr_5 = g.revenue_cagr_5;
    c->fcf_cagr_5 = g.fcf_cagr_5;
    c->growth_consistency = g.revenue_trend_r2;

    Piotroski pz;
    score_piotroski(cur, prev, &pz);
    c->f_score = pz.score;

    Beneish bn;
    score_beneish(cur, prev, &bn);
    c->m_score = bn.m;

    Altman az;
    score_altman(base, c->market_cap, &az);
    c->altman_z = az.z;

    /* Los filtros de solvencia se aplican sólo si hay dato: descartar por un
     * dato ausente sería confundir "no lo sé" con "está mal". */
    if (!IS_NA(c->altman_z) && c->altman_z < ctx->f->min_altman_z) return REJ_ALTMAN;
    if (!IS_NA(c->interest_coverage) &&
        c->interest_coverage < ctx->f->min_interest_coverage) return REJ_COVERAGE;

    return REJ_NONE;
}

static bool visit(const Instrument *in, void *ud)
{
    BuildCtx *ctx = (BuildCtx *)ud;
    ctx->n_evaluated++;

    size_t mark = arena_mark(ctx->a);
    Candidate c;
    RejectReason r = build_one(ctx, in, &c);
    ctx->by_reason[r]++;

    if (r == REJ_NONE) {
        arena_release(ctx->a, mark);     /* las series temporales ya no hacen falta */
        if (!vec_push(&ctx->cand, c)) { ctx->err = ERR_MEM; return false; }
    } else {
        arena_release(ctx->a, mark);
        LOG_D("%s descartado: %s", in->ticker, universe_reject_name(r));
    }
    return true;
}

Err universe_build(Arena *a, Db *db, Date as_of, const UniverseFilters *f,
                   const char *benchmark_ticker, Universe *out)
{
    memset(out, 0, sizeof *out);

    BuildCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.a = a; ctx.db = db; ctx.as_of = as_of; ctx.f = f;
    vec_init(&ctx.cand);

    /* Benchmark para la beta. Si no está, la beta queda NaN y el sub-score de
     * baja volatilidad se calcula con las métricas restantes. */
    RetSeries bench;
    int64_t bid = 0;
    if (benchmark_ticker && db_instrument_id(db, benchmark_ticker, &bid) == OK) {
        Bar *bb = NULL;
        size_t nbb = 0;
        if (db_price_load(db, a, bid, 0, as_of, &bb, &nbb) == OK && nbb > 60 &&
            ret_build(a, bb, nbb, &bench, NULL) == OK)
            ctx.bench = &bench;
    }
    if (!ctx.bench)
        LOG_W("sin benchmark '%s': la beta no se calculara",
              benchmark_ticker ? benchmark_ticker : "(ninguno)");

    TRY(db_instrument_each_priced(db, visit, &ctx));
    if (ctx.err != OK) { vec_free(&ctx.cand); return ctx.err; }

    size_t n = ctx.cand.len;
    if (n > 0) {
        Candidate *dst = ARENA_ARR(a, Candidate, n);
        if (!dst) { vec_free(&ctx.cand); return ERR_MEM; }
        memcpy(dst, ctx.cand.data, n * sizeof(Candidate));
        out->cand = dst;
        out->n_cand = n;
    }
    vec_free(&ctx.cand);

    out->n_evaluated = ctx.n_evaluated;
    memcpy(out->by_reason, ctx.by_reason, sizeof out->by_reason);
    out->n_rejected = ctx.n_evaluated - n;
    return OK;
}
