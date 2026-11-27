#include "advice.h"
#include "../analytics/cov.h"
#include "../analytics/stats.h"
#include "../backtest/metrics.h"
#include "../core/log.h"
#include "../model/optimize.h"
#include "../portfolio/tax_es.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char *const k_names[ADV__COUNT] = {
    "COMPRAR", "AMPLIAR", "MANTENER", "VIGILAR", "RECORTAR", "VENDER", "EVITAR"
};
static const char *const k_short[ADV__COUNT] = {
    "entrar", "ampliar", "mantener", "vigilar", "recortar", "salir", "evitar"
};

const char *advice_kind_name(AdviceKind k)
{
    return (k >= 0 && k < ADV__COUNT) ? k_names[k] : "?";
}
const char *advice_kind_short(AdviceKind k)
{
    return (k >= 0 && k < ADV__COUNT) ? k_short[k] : "?";
}

/* Mediana de una métrica dentro de un sector. Es la referencia contra la que
 * se explica cada número: decir "EV/EBIT 11,6x" no informa; decir "11,6x
 * frente a una mediana sectorial de 24,3x" sí. */
static double sector_median(const Candidate *c, size_t n, Sector s,
                            size_t offset, double *scratch)
{
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (c[i].sector != s) continue;
        double v = *(const double *)((const char *)&c[i] + offset);
        if (!IS_NA(v)) scratch[k++] = v;
    }
    if (k < 3) return NA;
    /* nan_median ordena una copia; aquí scratch ya son sólo válidos. */
    double tmp[256];
    if (k > 256) k = 256;
    return nan_median(scratch, k, tmp);
}

static void add_pro(Advice *ad, const char *fmt, ...)
{
    if (ad->n_pros >= ADV_MAX_REASONS) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ad->pros[ad->n_pros], sizeof ad->pros[0], fmt, ap);
    va_end(ap);
    ad->n_pros++;
}

static void add_con(Advice *ad, const char *fmt, ...)
{
    if (ad->n_cons >= ADV_MAX_REASONS) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ad->cons[ad->n_cons], sizeof ad->cons[0], fmt, ap);
    va_end(ap);
    ad->n_cons++;
}

static void add_note(AdviceReport *r, const char *fmt, ...)
{
    if (r->n_notes >= 8) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->portfolio_notes[r->n_notes], sizeof r->portfolio_notes[0], fmt, ap);
    va_end(ap);
    r->n_notes++;
}

/* Adjetivo para un percentil, para no escribir "percentil 83" en cada frase. */
static const char *level(double p)
{
    if (IS_NA(p)) return "sin datos";
    if (p >= 0.85) return "muy alta";
    if (p >= 0.65) return "alta";
    if (p >= 0.35) return "media";
    if (p >= 0.15) return "baja";
    return "muy baja";
}

/* --------------------------------------------------- redacción del caso --- */

static void explain(Advice *ad, const Candidate *c, const FactorScore *f)
{
    /* --- A FAVOR --- */

    if (!IS_NA(f->value) && f->value >= 0.6) {
        /* Sólo se afirma "barata para su sector" si de verdad está por debajo de
         * la mediana. En un sector con pocas empresas la propia candidata PUEDE
         * SER la mediana, y entonces la frase comparaba un número consigo mismo:
         * quedaba como un argumento cuando no lo era. */
        if (!IS_NA(ad->ev_ebit) && !IS_NA(ad->ev_ebit_sector) &&
            ad->ev_ebit < ad->ev_ebit_sector * 0.95)
            add_pro(ad, "Cotiza barata para su sector: EV/EBIT de %.1fx frente a una "
                        "mediana sectorial de %.1fx (percentil %d de valoracion).",
                    ad->ev_ebit, ad->ev_ebit_sector, (int)(f->value * 100));
        else if (!IS_NA(ad->ev_ebit))
            add_pro(ad, "Valoracion en el percentil %d de su sector (EV/EBIT de %.1fx, "
                        "en linea con la mediana sectorial); lo barato viene del resto "
                        "de multiplos, no del EV/EBIT.",
                    (int)(f->value * 100), ad->ev_ebit);
        else
            add_pro(ad, "Valoracion en el percentil %d de su sector.",
                    (int)(f->value * 100));

        if (!IS_NA(c->fcf_yield) && c->fcf_yield > 0.04)
            add_pro(ad, "Genera caja de sobra para lo que cuesta: rentabilidad del flujo "
                        "de caja libre del %.1f%%.", c->fcf_yield * 100);
    }

    if (!IS_NA(f->quality) && f->quality >= 0.6) {
        if (!IS_NA(c->roic) && !IS_NA(ad->roic_sector))
            add_pro(ad, "Negocio de calidad: ROIC del %.1f%% frente al %.1f%% de la "
                        "mediana del sector. Emplea bien el capital.",
                    c->roic * 100, ad->roic_sector * 100);
        else if (!IS_NA(c->roic))
            add_pro(ad, "ROIC del %.1f%%: emplea bien el capital.", c->roic * 100);

        if (c->f_score >= 7)
            add_pro(ad, "Piotroski %d/9: los fundamentales han MEJORADO el ultimo "
                        "ejercicio, no solo son buenos.", c->f_score);
        if (!IS_NA(c->accruals) && c->accruals < -0.02)
            add_pro(ad, "El beneficio viene respaldado por caja (accruals negativos): "
                        "senal de contabilidad limpia.");
    }

    if (!IS_NA(f->momentum) && f->momentum >= 0.65 && !IS_NA(c->mom_12_1))
        add_pro(ad, "El mercado ya lo esta reconociendo: %+.1f%% en doce meses "
                    "(excluyendo el ultimo, que suele revertir).", c->mom_12_1 * 100);

    if (!IS_NA(f->lowvol) && f->lowvol >= 0.7 && !IS_NA(c->volatility))
        add_pro(ad, "Tranquila para lo que es: volatilidad del %.1f%% anual, en la parte "
                    "baja de su sector. Menos drawdown es menos probabilidad de que "
                    "abandones la estrategia.", c->volatility * 100);

    if (!IS_NA(f->growth) && f->growth >= 0.65 && !IS_NA(c->revenue_cagr_5))
        add_pro(ad, "Crece de forma sostenida: ventas al %.1f%% anual los ultimos "
                    "cinco anios.", c->revenue_cagr_5 * 100);

    if (!IS_NA(c->net_debt_ebitda) && c->net_debt_ebitda < 0)
        add_pro(ad, "Tiene mas caja que deuda: aguanta un mal ciclo sin depender del banco.");

    /* --- EN CONTRA: lo que de verdad hay que leer --- */

    if (IS_NA(f->quality))
        add_con(ad, "NO se ha podido puntuar la calidad por falta de datos. Sin eso no se "
                    "puede descartar que sea una trampa de valor, asi que no entra.");
    else if (f->quality < 0.30)
        add_con(ad, "Calidad en el decil bajo del sector: barata, pero probablemente "
                    "por un motivo. Es el patron clasico de la trampa de valor.");
    else if (f->quality < 0.45)
        add_con(ad, "Calidad por debajo de la media del sector (percentil %d).",
                (int)(f->quality * 100));

    if (!IS_NA(f->momentum) && f->momentum < 0.15)
        add_con(ad, "Momentum en el decil bajo: lleva meses cayendo. Comprar aqui es "
                    "coger un cuchillo en el aire; conviene esperar a que se estabilice.");

    if (!IS_NA(f->value) && f->value < 0.25) {
        if (!IS_NA(ad->ev_ebit) && !IS_NA(ad->ev_ebit_sector) &&
            ad->ev_ebit > ad->ev_ebit_sector * 1.05)
            add_con(ad, "Esta cara: EV/EBIT de %.1fx contra %.1fx de mediana sectorial. "
                        "Buena empresa no es lo mismo que buena inversion al precio de hoy.",
                    ad->ev_ebit, ad->ev_ebit_sector);
        else
            add_con(ad, "Valoracion exigente respecto a su sector.");
    }

    if (!IS_NA(c->m_score) && c->m_score > -1.78)
        add_con(ad, "El M-Score de Beneish (%.2f) supera el umbral de alerta contable. "
                    "Tiene muchos falsos positivos, pero obliga a mirar las cuentas a mano "
                    "antes de comprar.", c->m_score);

    if (!IS_NA(c->dilution_1y) && c->dilution_1y > 0.03)
        add_con(ad, "Ha emitido un %.1f%% mas de acciones en un anio: tu parte del negocio "
                    "se encoge sola.", c->dilution_1y * 100);

    if (!IS_NA(c->net_debt_ebitda) && c->net_debt_ebitda > 3.0)
        add_con(ad, "Apalancamiento alto: deuda neta de %.1f veces el EBITDA.",
                c->net_debt_ebitda);

    if (!IS_NA(c->interest_coverage) && c->interest_coverage < 3.0)
        add_con(ad, "Cubre los intereses solo %.1f veces con el beneficio operativo: "
                    "poco margen si el negocio flojea.", c->interest_coverage);

    if (!IS_NA(c->altman_z) && c->altman_z < 1.81)
        add_con(ad, "Altman Z de %.2f, en zona de riesgo de quiebra.", c->altman_z);

    if (!IS_NA(c->growth_consistency) && c->growth_consistency < 0.4)
        add_con(ad, "El crecimiento es irregular (R2 de %.2f): la media esconde anios "
                    "muy dispares.", c->growth_consistency);
}

static void headline(Advice *ad, const FactorScore *f)
{
    const char *v = level(f->value), *q = level(f->quality), *m = level(f->momentum);

    switch (ad->kind) {
    case ADV_BUY:
        snprintf(ad->headline, sizeof ad->headline,
                 "Valoracion %s y calidad %s: el perfil que busca el modelo. "
                 "Entrada nueva con un %.1f%% de la cartera.",
                 v, q, ad->weight_target * 100);
        break;
    case ADV_ADD:
        snprintf(ad->headline, sizeof ad->headline,
                 "Ya la tienes, pero por debajo de su peso objetivo (%.1f%% frente a "
                 "%.1f%%). Ampliar con el dinero nuevo no cuesta impuestos.",
                 ad->weight_now * 100, ad->weight_target * 100);
        break;
    case ADV_HOLD:
        snprintf(ad->headline, sizeof ad->headline,
                 "En su sitio y sin motivo para tocarla. No hacer nada tambien es una "
                 "decision, y es la que menos cuesta.");
        break;
    case ADV_WATCH:
        snprintf(ad->headline, sizeof ad->headline,
                 "Buena empresa (calidad %s) pero con el momentum %s. El modelo prefiere "
                 "esperar a que deje de caer antes de entrar.", q, m);
        break;
    case ADV_TRIM:
        snprintf(ad->headline, sizeof ad->headline,
                 "Se ha revalorizado hasta el %.1f%% de la cartera, por encima del %.1f%% "
                 "que le corresponde. Recortar reduce concentracion.",
                 ad->weight_now * 100, ad->weight_target * 100);
        break;
    case ADV_SELL:
        snprintf(ad->headline, sizeof ad->headline,
                 "La tesis se ha deteriorado: ya no pasa los criterios con los que entro. "
                 "Salir cuesta %.2f EUR de impuestos.", (double)ad->tax_if_sold / 100.0);
        break;
    case ADV_AVOID:
        snprintf(ad->headline, sizeof ad->headline,
                 "Puntua bien en conjunto pero tiene un defecto que la descalifica. "
                 "Ver los motivos en contra.");
        break;
    default:
        ad->headline[0] = '\0';
    }
}

/* ------------------------------------------------------------ pipeline --- */

Err advice_build(Arena *a, Db *db, Date as_of, Cents new_cash, int top_n,
                 double core_pct, AdviceReport *out)
{
    if (core_pct < 0) core_pct = ADVICE_DEFAULT_CORE;
    memset(out, 0, sizeof *out);
    /* NA, no 0: una volatilidad que no se ha podido calcular no es "cero
     * volatilidad". Mostrarla como 0,0% seria mentir sobre el riesgo. */
    out->current_vol = out->target_vol = NA;
    if (top_n <= 0) top_n = 15;

    /* 1. Universo y score. */
    UniverseFilters uf;
    universe_default_filters(&uf);
    Universe u;
    TRY(universe_build(a, db, as_of, &uf, "SPY", &u));
    if (u.n_cand < 3)
        return err_setf(ERR_DATA,
            "solo %zu candidatos pasan los filtros: hacen falta mas datos cargados",
            u.n_cand);

    FactorWeights fw;
    factor_default_weights(&fw);
    FactorScore *fs = ARENA_ARR(a, FactorScore, u.n_cand);
    if (!fs) return ERR_MEM;
    TRY(factor_score_all(a, u.cand, u.n_cand, &fw, fs));

    /* 2. Cartera actual. */
    Portfolio pf;
    TRY(book_build(a, db, as_of, &pf));
    out->cash_available = pf.cash + new_cash;

    /* Volatilidad de la cartera TAL COMO ESTÁ HOY. Es la única cifra que hace
     * comparable el "objetivo" de más abajo: sin ella, decir que la cartera
     * propuesta tiene un 14% de volatilidad no dice si eso sube o baja. */
    if (pf.n >= 2 && pf.market_value > 0) {
        size_t mark = arena_mark(a);
        RetSeries *ps = ARENA_ARR(a, RetSeries, pf.n);
        double *pw = ARENA_ARR(a, double, pf.n);
        size_t pk = 0;
        if (ps && pw) {
            for (size_t i = 0; i < pf.n; i++) {
                Bar *bars = NULL;
                size_t nb = 0;
                if (db_price_load(db, a, pf.pos[i].instrument_id, 0, as_of, &bars, &nb) != OK
                    || nb < 260) continue;
                if (ret_build(a, bars, nb, &ps[pk], NULL) != OK) continue;
                pw[pk] = (double)pf.pos[i].market_value / (double)pf.market_value;
                pk++;
            }
            if (pk >= 2) {
                /* Renormalizar: si alguna posición se quedó sin serie, los pesos
                 * ya no suman 1 y la volatilidad saldría subestimada. */
                double s = 0;
                for (size_t i = 0; i < pk; i++) s += pw[i];
                if (s > 0) {
                    for (size_t i = 0; i < pk; i++) pw[i] /= s;
                    CovMatrix pc;
                    if (cov_build(a, ps, pk, true, COV_DEFAULT_LOOKBACK, &pc) == OK)
                        out->current_vol = cov_portfolio_vol(&pc, pw);
                }
            }
        }
        arena_release(a, mark);
    }

    /* 3. Pesos objetivo con el top elegible. */
    size_t *pick = ARENA_ARR(a, size_t, u.n_cand);
    bool *taken = ARENA_ARR(a, bool, u.n_cand);
    if (!pick || !taken) return ERR_MEM;
    size_t npick = 0;

    /* Primero se conservan las que ya tienes y siguen siendo razonables: es la
     * histeresis de seleccion, y sin ella la rotacion se dispara. */
    for (size_t x = 0; x < pf.n && (int)npick < top_n; x++) {
        for (size_t i = 0; i < u.n_cand; i++) {
            if (u.cand[i].instrument_id != pf.pos[x].instrument_id) continue;
            if (!fs[i].eligible || fs[i].rank > top_n * 2) break;
            pick[npick++] = i;
            taken[i] = true;
            break;
        }
    }
    for (int rank = 1; rank <= (int)u.n_cand && (int)npick < top_n; rank++)
        for (size_t i = 0; i < u.n_cand; i++)
            if (fs[i].rank == rank && fs[i].eligible && !taken[i]) {
                pick[npick++] = i;
                taken[i] = true;
                break;
            }

    double *targets = ARENA_ARR(a, double, u.n_cand);
    if (!targets) return ERR_MEM;
    for (size_t i = 0; i < u.n_cand; i++) targets[i] = 0;

    if (npick >= 2) {
        RetSeries *series = ARENA_ARR(a, RetSeries, npick);
        int *sect = ARENA_ARR(a, int, npick);
        double *expd = ARENA_ARR(a, double, npick);
        size_t *kept = ARENA_ARR(a, size_t, npick);
        if (!series || !sect || !expd || !kept) return ERR_MEM;

        size_t k = 0;
        for (size_t i = 0; i < npick; i++) {
            const Candidate *c = &u.cand[pick[i]];
            Bar *bars = NULL;
            size_t nb = 0;
            if (db_price_load(db, a, c->instrument_id, 0, as_of, &bars, &nb) != OK || nb < 260)
                continue;
            if (ret_build(a, bars, nb, &series[k], NULL) != OK) continue;
            sect[k] = (int)c->sector;
            expd[k] = (fs[pick[i]].composite - 0.5) * 0.04;
            kept[k] = pick[i];
            k++;
        }
        if (k >= 2) {
            CovMatrix cov;
            if (cov_build(a, series, k, true, COV_DEFAULT_LOOKBACK, &cov) == OK) {
                OptConstraints oc;
                opt_default_constraints(&oc);
                double *w = ARENA_ARR(a, double, k);
                if (w && opt_weights(a, OPT_HRP, &cov, expd, sect, &oc, w) == OK) {
                    /* Los pesos del optimizador suman 1 sobre la parte de
                     * acciones. Hay que escalarlos por el hueco que deja el
                     * nucleo o la cartera sumaria mas del 100%: el nucleo al
                     * 60% mas una seleccion al 100% son 160%. */
                    double sat = 1.0 - core_pct;
                    if (sat < 0) sat = 0;
                    for (size_t i = 0; i < k; i++) targets[kept[i]] = w[i] * sat;
                    out->target_vol = cov_portfolio_vol(&cov, w);
                }
            }
        }
    }

    /* 4. Plan de ordenes con coste fiscal. */
    RebalanceRules rules;
    rules_default(&rules);
    TaxScale scale;
    tax_es_default_scale(&scale);
    RebalancePlan plan;
    memset(&plan, 0, sizeof plan);
    rules_build_plan(a, db, &pf, u.cand, fs, u.n_cand, targets, new_cash,
                     &rules, &scale, &plan);

    /* 5. Medianas sectoriales, para poder explicar cada numero en contexto. */
    double *scratch = ARENA_ARR(a, double, u.n_cand);
    if (!scratch) return ERR_MEM;
    double med_ev[SEC__COUNT], med_roic[SEC__COUNT];
    for (int s = 0; s < SEC__COUNT; s++) {
        med_ev[s]   = sector_median(u.cand, u.n_cand, (Sector)s,
                                    offsetof(Candidate, ev_ebit), scratch);
        med_roic[s] = sector_median(u.cand, u.n_cand, (Sector)s,
                                    offsetof(Candidate, roic), scratch);
    }

    /* 6. Redactar una recomendacion por candidato relevante. */
    Advice *items = ARENA_ARR(a, Advice, u.n_cand);
    if (!items) return ERR_MEM;
    size_t n = 0;

    Cents total = pf.market_value + pf.cash + new_cash;
    if (total <= 0) total = new_cash > 0 ? new_cash : 1;

    for (size_t i = 0; i < u.n_cand; i++) {
        const Candidate *c = &u.cand[i];
        const FactorScore *f = &fs[i];

        /* Posicion actual, si la hay. */
        const PosView *pos = NULL;
        for (size_t x = 0; x < pf.n; x++)
            if (pf.pos[x].instrument_id == c->instrument_id) { pos = &pf.pos[x]; break; }

        bool selected = targets[i] > 0;
        /* Se incluyen: lo que tienes, lo seleccionado, y los que rozan el corte
         * (para poder decir "vigilar"). Lo demas es ruido. */
        bool relevant = pos || selected || (f->rank <= top_n * 2 && !IS_NA(f->composite));
        if (!relevant) continue;

        Advice *ad = &items[n];
        memset(ad, 0, sizeof *ad);
        snprintf(ad->ticker, sizeof ad->ticker, "%s", c->ticker);
        snprintf(ad->name, sizeof ad->name, "%s", c->name);
        snprintf(ad->sector, sizeof ad->sector, "%s", sector_name(c->sector));
        ad->rank = f->rank;
        ad->score = f->composite;
        ad->value = f->value; ad->quality = f->quality; ad->momentum = f->momentum;
        ad->lowvol = f->lowvol; ad->growth = f->growth;
        ad->ev_ebit = c->ev_ebit;
        ad->ev_ebit_sector = med_ev[c->sector];
        ad->roic = c->roic;
        ad->roic_sector = med_roic[c->sector];
        ad->fcf_yield = c->fcf_yield;
        ad->oper_margin = c->oper_margin;
        ad->mom_12_1 = c->mom_12_1;
        ad->volatility = c->volatility;
        ad->revenue_cagr_5 = c->revenue_cagr_5;
        ad->f_score = c->f_score;
        ad->price = (Cents)llround(c->price * 100.0);
        ad->in_portfolio = pos != NULL;
        ad->weight_now = pos ? (double)pos->market_value / (double)total : 0.0;
        ad->weight_target = targets[i];

        /* La orden concreta, si el motor de reglas propuso alguna. */
        for (size_t o = 0; o < plan.n; o++) {
            if (strcmp(plan.order[o].ticker, c->ticker) != 0) continue;
            ad->amount = plan.order[o].value;
            ad->qty = plan.order[o].qty;
            ad->tax_if_sold = plan.order[o].tax_cost;
            break;
        }

        /* Decidir la accion. El orden de las comprobaciones ES la politica. */
        if (!f->eligible && !pos) {
            ad->kind = IS_NA(f->momentum) || f->momentum >= 0.15 ? ADV_AVOID : ADV_WATCH;
        } else if (pos && !selected) {
            ad->kind = ADV_SELL;
        } else if (pos && ad->weight_now > ad->weight_target + rules.band_absolute) {
            ad->kind = ADV_TRIM;
        } else if (pos && ad->weight_target - ad->weight_now > rules.band_absolute) {
            ad->kind = ADV_ADD;
        } else if (pos) {
            ad->kind = ADV_HOLD;
        } else if (selected) {
            ad->kind = ADV_BUY;
        } else {
            ad->kind = ADV_WATCH;
        }

        /* Conviccion: el score, corregido por lo que juega en contra. */
        double conv = IS_NA(f->composite) ? 0.4 : f->composite;
        if (f->veto_quality) conv *= 0.45;
        if (f->veto_momentum) conv *= 0.7;
        if (f->flag_accounting) conv *= 0.8;
        if (IS_NA(f->quality)) conv *= 0.6;
        ad->conviction = (int)lround(conv * 100);

        explain(ad, c, f);
        headline(ad, f);

        /* Una idea de compra SIN importe no puede quedarse callada.
         *
         * Pasaba esto: el sistema decia "entrar en ED" y no ponia cantidad, y
         * el usuario concluia, con razon, que el programa no calculaba. En
         * realidad si calculaba: con el dinero indicado la orden salia tan
         * pequena que la comision se llevaba una parte indecente, y la regla
         * la descartaba. Eso hay que DECIRLO, porque es informacion util: no
         * es que el sistema falle, es que no tienes dinero suficiente para
         * repartir entre tantas ideas. */
        if ((ad->kind == ADV_BUY || ad->kind == ADV_ADD) && ad->amount == 0) {
            Cents want = (Cents)llround(ad->weight_target * (double)total);
            if (new_cash <= 0)
                add_con(ad, "No se propone cantidad porque no has indicado cuanto dinero "
                            "tienes para invertir. Escribelo y el sistema te dira cuantas "
                            "acciones comprar.");
            else
                add_con(ad, "Con %.2f EUR disponibles, a esta idea le tocarian unos %.2f "
                            "EUR, y la comision se comeria demasiada parte. El sistema no "
                            "propone ordenes que no cubran su propio coste: con ese dinero "
                            "es mejor concentrarlo en menos ideas.",
                        (double)new_cash / 100.0, (double)want / 100.0);
            snprintf(ad->headline, sizeof ad->headline,
                     "Buena idea, pero hoy no te sale a cuenta: la parte que le tocaria "
                     "(%.2f EUR) no cubre la comision.", (double)want / 100.0);
        }

        /* Una venta forzada necesita su propio motivo, no el generico. */
        if (ad->kind == ADV_SELL) {
            ad->n_pros = 0;
            if (IS_NA(f->composite))
                add_con(ad, "Ya no se puede puntuar: faltan datos para evaluarla.");
            else if (f->veto_quality)
                add_con(ad, "La calidad ha caido al decil bajo de su sector.");
            else
                add_con(ad, "Ha salido de la seleccion: hay %d candidatos con mejor "
                            "perfil combinado.", top_n);
            if (ad->tax_if_sold > 0)
                add_con(ad, "Vender realiza %.2f EUR de impuestos. Comprueba que compensa "
                            "antes de ejecutar.", (double)ad->tax_if_sold / 100.0);
        }

        n++;
    }

    /* Ordenar: primero lo accionable, y dentro por conviccion. */
    static const int order_rank[ADV__COUNT] = { 0, 1, 4, 5, 2, 3, 6 };
    for (size_t i = 1; i < n; i++) {
        Advice key = items[i];
        size_t j = i;
        while (j > 0) {
            int a1 = order_rank[items[j - 1].kind], a2 = order_rank[key.kind];
            if (a1 < a2 || (a1 == a2 && items[j - 1].conviction >= key.conviction)) break;
            items[j] = items[j - 1];
            j--;
        }
        items[j] = key;
    }

    for (size_t i = 0; i < n; i++) {
        switch (items[i].kind) {
        case ADV_BUY:   out->n_buy++; break;
        case ADV_ADD:   out->n_add++; break;
        case ADV_HOLD:  out->n_hold++; break;
        case ADV_WATCH: out->n_watch++; break;
        case ADV_TRIM:  out->n_trim++; break;
        case ADV_SELL:  out->n_sell++; break;
        case ADV_AVOID: out->n_avoid++; break;
        default: break;
        }
        if (items[i].kind == ADV_BUY || items[i].kind == ADV_ADD)
            out->cash_to_deploy += items[i].amount;
    }

    out->item = items;
    out->n = n;

    /* 7. Diagnostico de la cartera en conjunto. */
    if (pf.n == 0) {
        snprintf(out->portfolio_headline, sizeof out->portfolio_headline,
                 "No hay cartera registrada todavia: estas son %zu ideas de entrada "
                 "ordenadas por conviccion.", out->n_buy);
        add_note(out, "Registra tus operaciones reales para que el sistema pueda contar "
                      "el coste fiscal de cada venta y darte ordenes concretas.");
    } else {
        snprintf(out->portfolio_headline, sizeof out->portfolio_headline,
                 /* Redactado sin plurales que concordar: con 1 ampliacion la frase
                  * anterior decia "1 ampliaciones". */
                 "%zu posiciones. El modelo propone: entrar en %zu, ampliar %zu, "
                 "recortar %zu y salir de %zu.",
                 pf.n, out->n_buy, out->n_add, out->n_trim, out->n_sell);

        /* Concentracion por sector: el error mas comun y el menos visible. */
        struct { char key[48]; double w; int cnt; } sect[32];
        size_t ns = 0;
        for (size_t i = 0; i < pf.n; i++) {
            const char *s = pf.pos[i].sector[0] ? pf.pos[i].sector : "(sin clasificar)";
            size_t j = 0;
            for (; j < ns; j++) if (strcmp(sect[j].key, s) == 0) break;
            if (j == ns && ns < 32) { snprintf(sect[ns].key, 48, "%.47s", s); sect[ns].w = 0; sect[ns].cnt = 0; ns++; }
            if (j < 32) { sect[j].w += pf.pos[i].weight; sect[j].cnt++; }
        }
        for (size_t j = 0; j < ns; j++)
            if (sect[j].w > 0.30)
                add_note(out, "Concentracion: %s pesa el %.0f%% de la cartera. Por encima "
                              "del 30%% en un solo sector el riesgo deja de estar "
                              "diversificado.", sect[j].key, sect[j].w * 100);

        double wmax = 0;
        const char *tmax = "";
        for (size_t i = 0; i < pf.n; i++)
            if (pf.pos[i].weight > wmax) { wmax = pf.pos[i].weight; tmax = pf.pos[i].ticker; }
        if (wmax > 0.15)
            add_note(out, "%s es el %.0f%% de la cartera. Una sola posicion por encima del "
                          "15%% convierte tu resultado en la historia de esa empresa.",
                     tmax, wmax * 100);

        if (pf.n < 10)
            add_note(out, "Con %zu posiciones la diversificacion es limitada. El diseno "
                          "apunta a entre 15 y 30.", pf.n);

        if (plan.sells_suppressed)
            add_note(out, "Hay %zu posiciones por encima de su peso que NO se recomienda "
                          "vender: el impuesto y las comisiones superarian la mejora "
                          "esperada. No tocarlas es la decision correcta.",
                     plan.n_suppressed);

        if (new_cash > 0)
            add_note(out, "El dinero nuevo se dirige primero a las posiciones "
                          "infraponderadas: rebalancear por aportacion no cuesta "
                          "impuestos, vender si.");
    }

    add_note(out, "Estas recomendaciones salen de un modelo con pesos fijados a priori "
                  "(value 25%%, calidad 30%%, momentum 15%%, baja volatilidad 15%%, "
                  "crecimiento 15%%) y comparan cada empresa contra su PROPIO SECTOR.");
    /* Lo que dice el ultimo backtest REAL, no una frase fija. Una afirmacion
     * como "no bate al indice" deja de ser cierta en cuanto cambia el universo,
     * y una frase obsoleta en un sistema de decisiones es peor que no decir
     * nada. */
    {
        BacktestVerdict v;
        bt_verdict_load(db, &v);
        if (!v.valid) {
            add_note(out, "Todavia no has lanzado ningun backtest, asi que NO HAY NINGUNA "
                          "prueba de que este modelo funcione. Lanzalo antes de poner "
                          "dinero: invest backtest --from 2015-01-02 --html");
        } else if (IS_NA(v.excess_cagr)) {
            add_note(out, "El ultimo backtest no tenia indice con el que compararse, asi "
                          "que no se sabe si el modelo aporta algo.");
        } else if (v.excess_cagr <= 0) {
            add_note(out, "El ultimo backtest da %+.2f puntos anuales FRENTE AL INDICE: el "
                          "modelo pierde contra comprar un fondo indexado y no tocarlo. "
                          "Esa es la alternativa a batir.", v.excess_cagr * 100.0);
        } else if (!IS_NA(v.deflated_sharpe) && v.deflated_sharpe < 0.95) {
            add_note(out, "El ultimo backtest saca %+.2f puntos anuales sobre el indice, "
                          "PERO el Deflated Sharpe (%.0f%%, tras %d pruebas) dice que ese "
                          "exceso NO se distingue del azar. Ademas el universo son empresas "
                          "que HOY siguen en el indice, un sesgo que infla el resultado "
                          "entre 1 y 4 puntos: mas que la ventaja entera. Trata la ventaja "
                          "como no demostrada.",
                     v.excess_cagr * 100.0, v.deflated_sharpe * 100.0, v.trials);
        } else {
            add_note(out, "El ultimo backtest saca %+.2f puntos anuales sobre el indice con "
                          "un information ratio de %.2f y sobrevive al Deflated Sharpe. "
                          "Aun asi, el universo son las empresas que HOY siguen en el "
                          "indice, y ese sesgo solo juega a favor del modelo.",
                     v.excess_cagr * 100.0, v.information_ratio);
        }
    }

    /* El nucleo indexado. Se calcula al final y sobre el mismo total, para que
     * los pesos de las dos partes se sumen y sean comparables. */
    if (core_pct > 0) {
        Cents investable = new_cash > 0 ? new_cash : pf.cash;
        if (core_build(a, db, as_of, &pf, core_pct, investable, &out->core) == OK) {
            out->has_core = true;
            add_note(out, "%s", out->core.rationale);
        } else {
            add_note(out, "No hay fondos indexados cargados, asi que no se propone "
                          "nucleo. Cargalos con: invest fetch --file universo/etf.txt "
                          "y despues invest mark-etf --file universo/etf.txt");
        }
    }
    return OK;
}
