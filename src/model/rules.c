#include "rules.h"
#include "../analytics/stats.h"
#include "../core/log.h"
#include "../core/vec.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *const k_act[ACT__COUNT] = {
    "MANTENER", "COMPRAR", "AMPLIAR", "RECORTAR", "VENDER"
};

const char *action_name(Action a)
{
    return (a >= 0 && a < ACT__COUNT) ? k_act[a] : "?";
}

void rules_default(RebalanceRules *r)
{
    memset(r, 0, sizeof *r);
    r->band_absolute     = 0.02;   /* 2 puntos porcentuales */
    r->band_relative     = 0.25;   /* y un 25% del peso objetivo */
    r->min_order_vs_cost = 40.0;   /* que la comisión no se coma el ajuste */
    r->enter_percentile  = 0.70;
    r->exit_percentile   = 0.50;   /* histéresis: se entra al 70 y se sale al 50 */
    r->commission_fixed  = 100;    /* 1,00 EUR */
    r->commission_pct    = 0.0005;
    r->fx_spread         = 0.0025; /* 0,25% por conversión de divisa */
    r->max_weight        = 0.08;
    r->max_positions     = 30;
    r->allow_sells       = true;
}

static Cents commission_for(const RebalanceRules *r, Cents value)
{
    Cents pct = (Cents)llround((double)value * r->commission_pct);
    return pct > r->commission_fixed ? pct : r->commission_fixed;
}

/* Beneficio esperado de mover dinero de una posición a otra.
 *
 * `score_gain` es la diferencia de score (0..1). Se traduce a rentabilidad
 * anual esperada con una sensibilidad DELIBERADAMENTE BAJA: del backtest sale
 * que un decil de score vale entre 0,5 y 2 puntos anuales. Poner aquí un
 * número optimista haría que el sistema justificara cualquier rotación, que es
 * justo lo que hay que evitar. */
#define SCORE_TO_ANNUAL_RETURN 0.015    /* 1,5 puntos por decil completo */
#define EXPECTED_HOLDING_YEARS 3.0

static Cents expected_benefit(double score_gain, Cents value)
{
    if (score_gain <= 0) return 0;
    double annual = score_gain * 10.0 * SCORE_TO_ANNUAL_RETURN;  /* deciles */
    return (Cents)llround((double)value * annual * EXPECTED_HOLDING_YEARS);
}

typedef struct { const Candidate *c; const FactorScore *f; double target; } Cand;

static const Cand *find_cand(const Cand *list, size_t n, const char *ticker)
{
    for (size_t i = 0; i < n; i++)
        if (strcmp(list[i].c->ticker, ticker) == 0) return &list[i];
    return NULL;
}

Err rules_build_plan(Arena *a, Db *db, const Portfolio *pf,
                     const Candidate *cand, const FactorScore *fs, size_t n_cand,
                     const double *targets, Cents new_cash,
                     const RebalanceRules *r, const TaxScale *scale,
                     RebalancePlan *out)
{
    memset(out, 0, sizeof *out);
    out->cash_available = new_cash + (pf ? pf->cash : 0);

    Cand *list = ARENA_ARR(a, Cand, n_cand ? n_cand : 1);
    if (!list) return ERR_MEM;
    for (size_t i = 0; i < n_cand; i++) {
        list[i].c = &cand[i];
        list[i].f = &fs[i];
        list[i].target = targets ? targets[i] : 0.0;
    }

    /* Valor de referencia: cartera actual + dinero nuevo. Los pesos objetivo
     * se aplican sobre el total futuro, no sobre el actual. */
    Cents total = (pf ? pf->market_value : 0) + new_cash + (pf ? pf->cash : 0);
    if (total <= 0) return err_setf(ERR_DATA, "cartera sin valor: nada que rebalancear");

    VEC(Order) orders;
    vec_init(&orders);

    Cents cash_left = out->cash_available;
    Cents moved = 0;

    /* ---- 1. Posiciones actuales: mantener, recortar o vender ------------- */
    for (size_t i = 0; pf && i < pf->n; i++) {
        const PosView *p = &pf->pos[i];
        const Cand *cd = find_cand(list, n_cand, p->ticker);

        double w_cur = (double)p->market_value / (double)total;
        double w_tgt = cd ? cd->target : 0.0;
        /* El composite es una MEDIA de percentiles: se concentra alrededor de
         * 0,5 y nunca llega a 0,9. El umbral de histeresis se compara contra
         * el percentil cross-sectional, que si recorre todo el rango. */
        double score = cd ? (double)cd->f->percentile / 100.0 : NA;

        Order o;
        memset(&o, 0, sizeof o);
        snprintf(o.ticker, sizeof o.ticker, "%s", p->ticker);
        o.instrument_id = p->instrument_id;
        o.w_current = w_cur;
        o.w_target = w_tgt;
        o.drift = w_cur - w_tgt;
        o.price = p->price;
        o.score = score;
        o.action = ACT_HOLD;

        /* Histéresis: sigue dentro mientras no caiga por debajo de la salida.
         * Sin esto, una acción entra y sale cada trimestre por ruido. */
        bool below_exit = !IS_NA(score) && score < r->exit_percentile;
        bool not_candidate = (cd == NULL);

        /* Venta IMPUESTA por deterioro de tesis: la empresa ha dejado de pasar
         * los filtros o su score se ha hundido. Aqui el coste fiscal se paga y
         * se informa, pero no frena la decision. */
        bool forced_exit = not_candidate || below_exit;
        if (forced_exit) {
            w_tgt = 0.0;
            o.w_target = 0.0;
            o.drift = w_cur;
            snprintf(o.reason, sizeof o.reason, "%s",
                     not_candidate ? "ya no pasa los filtros del universo"
                                   : "score por debajo del umbral de salida");
        }

        if (o.drift <= 0) {
            /* Infraponderada: se trata en la fase de compras. */
            if (!vec_push(&orders, o)) { vec_free(&orders); return ERR_MEM; }
            continue;
        }

        /* Bandas: hay que superar las dos. */
        bool band_ok = o.drift >= r->band_absolute &&
                       (w_tgt <= 0 || o.drift / w_tgt >= r->band_relative);
        if (!band_ok) {
            snprintf(o.reason, sizeof o.reason, "desviacion dentro de banda");
            if (!vec_push(&orders, o)) { vec_free(&orders); return ERR_MEM; }
            continue;
        }

        if (!r->allow_sells) {
            snprintf(o.reason, sizeof o.reason, "sobrepeso, pero las ventas estan desactivadas");
            if (!vec_push(&orders, o)) { vec_free(&orders); return ERR_MEM; }
            continue;
        }

        /* Cuánto hay que vender. */
        Cents target_value = (Cents)llround(w_tgt * (double)total);
        Cents excess = p->market_value - target_value;
        if (excess <= 0 || p->price <= 0) {
            if (!vec_push(&orders, o)) { vec_free(&orders); return ERR_MEM; }
            continue;
        }
        double qty = floor((double)excess / (double)p->price);
        if (qty < 1) {
            snprintf(o.reason, sizeof o.reason, "el ajuste no llega ni a una accion");
            if (!vec_push(&orders, o)) { vec_free(&orders); return ERR_MEM; }
            continue;
        }
        if (qty > lots_qty(&p->lots)) qty = lots_qty(&p->lots);

        Cents value = (Cents)llround(qty * (double)p->price);
        Cents comm = commission_for(r, value);
        bool wash = tax_wash_sale_blocked(db, p->instrument_id, pf->as_of);

        SaleCost sc;
        tax_sale_cost(scale, &p->lots, qty, p->price, comm, r->fx_spread,
                      0, 0, wash, &sc);

        o.qty = qty;
        o.value = value;
        o.commission = comm;
        o.tax_cost = sc.tax_due;
        o.wash_sale_risk = sc.wash_sale_risk;

        /* ¿Compensa? Se compara el beneficio esperado de mover ese dinero a
         * algo mejor contra lo que cuesta de verdad moverlo. */
        double best_score = 0;
        for (size_t j = 0; j < n_cand; j++)
            if (!IS_NA(list[j].f->composite) && list[j].f->eligible &&
                list[j].f->composite > best_score) best_score = list[j].f->composite;

        double gain = IS_NA(score) ? best_score : (best_score - score);
        Cents benefit = expected_benefit(gain, value);
        Cents cost = comm + sc.fx_cost + sc.tax_due + commission_for(r, value);
        o.net_benefit = benefit - cost;

        /* El control de coste se aplica a TODA venta discrecional, tambien a
         * las liquidaciones completas por haber salido del top N. Limitarlo a
         * los sobrepesos dejaba que una salida entera esquivara el filtro y
         * pagara miles de euros de impuestos sin comprobar si compensaba. */
        if (o.net_benefit <= 0 && !forced_exit) {
            out->sells_suppressed = true;
            out->n_suppressed++;
            o.action = ACT_HOLD;
            snprintf(o.reason, sizeof o.reason,
                     "vender costaria %.2f EUR (%.2f de impuestos) y solo aporta %.2f",
                     (double)cost / 100.0, (double)sc.tax_due / 100.0,
                     (double)benefit / 100.0);
        } else {
            o.action = (w_tgt <= 0) ? ACT_SELL : ACT_TRIM;
            if (!o.reason[0])
                snprintf(o.reason, sizeof o.reason, "sobrepeso de %.1f p.p.", o.drift * 100.0);
            else if (!forced_exit)
                snprintf(o.reason, sizeof o.reason,
                         "fuera de la seleccion; vender compensa (+%.2f EUR netos)",
                         (double)o.net_benefit / 100.0);
            cash_left += value - comm - sc.tax_due;
            moved += value;
            out->total_commissions += comm;
            out->total_tax += sc.tax_due;
            out->n_sells++;
        }

        if (!vec_push(&orders, o)) { vec_free(&orders); return ERR_MEM; }
    }

    /* ---- 2. Compras: primero con el dinero nuevo ------------------------- */

    /* Orden de prioridad: mayor infraponderación primero. Así el flujo nuevo
     * corrige lo que más se ha desviado, que es exactamente el rebalanceo
     * gratis del que habla research/08. */
    size_t *ord = ARENA_ARR(a, size_t, n_cand ? n_cand : 1);
    if (!ord) { vec_free(&orders); return ERR_MEM; }
    for (size_t i = 0; i < n_cand; i++) ord[i] = i;

    double *underweight = ARENA_ARR(a, double, n_cand ? n_cand : 1);
    if (!underweight) { vec_free(&orders); return ERR_MEM; }
    for (size_t i = 0; i < n_cand; i++) {
        double w_cur = 0;
        for (size_t j = 0; pf && j < pf->n; j++)
            if (strcmp(pf->pos[j].ticker, list[i].c->ticker) == 0)
                w_cur = (double)pf->pos[j].market_value / (double)total;
        underweight[i] = list[i].target - w_cur;
    }
    for (size_t i = 1; i < n_cand; i++) {
        size_t key = ord[i];
        size_t j = i;
        while (j > 0 && underweight[ord[j - 1]] < underweight[key]) { ord[j] = ord[j - 1]; j--; }
        ord[j] = key;
    }

    /* Reparto del dinero disponible ENTRE TODAS las compras, no por orden de
     * llegada.
     *
     * Antes esto era un bucle avaricioso: los primeros de la lista se comían
     * toda la caja y los siguientes salían recomendados pero sin importe, que
     * es la peor respuesta posible a "¿cuánto compro?". Ahora se calcula lo que
     * pide cada uno y, si no cabe todo, se escala proporcionalmente: con 5.000 €
     * y cinco ideas, entran las cinco a su parte, no dos enteras y tres a cero.
     *
     * Los que al escalar se quedan por debajo del mínimo que justifica la
     * comisión se descartan y su parte se reparte entre los demás; por eso hace
     * falta iterar. */
    Cents *want_of = ARENA_ARR(a, Cents, n_cand ? n_cand : 1);
    bool *buying = ARENA_ARR(a, bool, n_cand ? n_cand : 1);
    if (!want_of || !buying) { vec_free(&orders); return ERR_MEM; }

    Cents want_total = 0;
    for (size_t k = 0; k < n_cand; k++) {
        size_t i = ord[k];
        const Cand *cd = &list[i];
        want_of[i] = 0;
        buying[i] = false;
        if (cd->target <= 0 || !cd->f->eligible) continue;
        if (underweight[i] <= 0) continue;

        double w_cur0 = cd->target - underweight[i];
        bool is_new0 = w_cur0 <= 1e-9;
        double pctl0 = (double)cd->f->percentile / 100.0;
        if (is_new0 && pctl0 < r->enter_percentile) continue;

        bool band_ok0 = underweight[i] >= r->band_absolute &&
                        underweight[i] / cd->target >= r->band_relative;
        if (!band_ok0 && !is_new0) continue;

        Cents price0 = (Cents)llround(cd->c->price * 100.0);
        if (price0 <= 0) continue;

        Cents w = (Cents)llround(underweight[i] * (double)total);
        if (w <= 0) continue;
        want_of[i] = w;
        buying[i] = true;
        want_total += w;
    }

    /* Factor de escala: si lo que se quiere comprar cabe en la caja, se compra
     * entero; si no, todos reciben la misma fracción de lo que pedían. */
    double scale_buy = 1.0;
    if (want_total > cash_left && want_total > 0)
        scale_buy = (double)cash_left / (double)want_total;

    for (int pass = 0; pass < 4; pass++) {
        bool dropped = false;
        Cents live_want = 0;
        for (size_t i = 0; i < n_cand; i++) if (buying[i]) live_want += want_of[i];
        if (live_want <= 0) break;
        scale_buy = (live_want > cash_left) ? (double)cash_left / (double)live_want : 1.0;

        for (size_t i = 0; i < n_cand; i++) {
            if (!buying[i]) continue;
            Cents budget = (Cents)llround((double)want_of[i] * scale_buy);
            Cents price = (Cents)llround(list[i].c->price * 100.0);
            Cents comm = commission_for(r, budget);
            /* Una orden que no llega ni para una acción, o que se come la
             * comisión, no es una orden: es ruido caro. */
            if (budget <= comm * (Cents)llround(r->min_order_vs_cost) ||
                price <= 0 || budget < price) {
                buying[i] = false;
                dropped = true;
            }
        }
        if (!dropped) break;
    }

    for (size_t k = 0; k < n_cand; k++) {
        size_t i = ord[k];
        const Cand *cd = &list[i];
        if (!buying[i]) continue;

        double w_cur = cd->target - underweight[i];
        bool is_new = w_cur <= 1e-9;
        double pctl = (double)cd->f->percentile / 100.0;

        Cents price = (Cents)llround(cd->c->price * 100.0);
        Cents want = (Cents)llround((double)want_of[i] * scale_buy);
        Cents budget = want < cash_left ? want : cash_left;
        Cents comm = commission_for(r, budget);
        if (budget <= comm * (Cents)llround(r->min_order_vs_cost)) continue;

        double qty = floor((double)(budget - comm) / (double)price);
        if (qty < 1) continue;

        Cents value = (Cents)llround(qty * (double)price);
        comm = commission_for(r, value);
        /* El universo es US por ahora, y EE. UU. no tiene ITF. Cuando entre
         * Europa hay que pasar aqui el pais real del instrumento: comprar
         * espanolas cuesta un 0,2% extra que no se ve por ningun lado. */
        Cents itf = tax_itf_on_buy("US", value, cd->c->market_cap);
        Cents total_cost = value + comm + itf;
        if (total_cost > cash_left) continue;

        Order o;
        memset(&o, 0, sizeof o);
        snprintf(o.ticker, sizeof o.ticker, "%s", cd->c->ticker);
        o.instrument_id = cd->c->instrument_id;
        o.action = is_new ? ACT_BUY : ACT_ADD;
        o.w_current = w_cur;
        o.w_target = cd->target;
        o.drift = -underweight[i];
        o.qty = qty;
        o.price = price;
        o.value = value;
        o.commission = comm + itf;
        o.score = pctl;
        snprintf(o.reason, sizeof o.reason, "%s (percentil %d, infrapeso de %.1f p.p.)",
                 is_new ? "alta en cartera" : "ampliar con el dinero nuevo",
                 cd->f->percentile, underweight[i] * 100.0);

        cash_left -= total_cost;
        moved += value;
        out->total_commissions += comm + itf;
        out->n_buys++;
        if (!vec_push(&orders, o)) { vec_free(&orders); return ERR_MEM; }
    }

    out->cash_used = out->cash_available - cash_left;
    out->turnover = total > 0 ? (double)moved / (double)total : 0.0;

    size_t n = orders.len;
    if (n) {
        Order *dst = ARENA_ARR(a, Order, n);
        if (!dst) { vec_free(&orders); return ERR_MEM; }
        memcpy(dst, orders.data, n * sizeof(Order));
        out->order = dst;
        out->n = n;
    }
    vec_free(&orders);
    return OK;
}
