#include "holdings.h"
#include "../analytics/stats.h"
#include "../core/log.h"
#include "../model/factor.h"
#include "../model/universe.h"
#include "../portfolio/tax_es.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char *const k_verdict[HOLD__COUNT] = {
    "AMPLIAR", "MANTENER", "RECORTAR", "VENDER", "VIGILAR"
};

const char *hold_verdict_name(HoldVerdict v)
{
    return (v >= 0 && v < HOLD__COUNT) ? k_verdict[v] : "?";
}

static void add_pro(Holding *h, const char *fmt, ...)
{
    if (h->n_pros >= HOLD_MAX_REASONS) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(h->pros[h->n_pros], sizeof h->pros[0], fmt, ap);
    va_end(ap);
    h->n_pros++;
}

static void add_con(Holding *h, const char *fmt, ...)
{
    if (h->n_cons >= HOLD_MAX_REASONS) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(h->cons[h->n_cons], sizeof h->cons[0], fmt, ap);
    va_end(ap);
    h->n_cons++;
}

static void add_note(HoldingsReview *r, const char *fmt, ...)
{
    if (r->n_notes >= 8) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->notes[r->n_notes], sizeof r->notes[0], fmt, ap);
    va_end(ap);
    r->n_notes++;
}

/* ------------------------------------------------- comportamiento de precio --- */

/* Rentabilidad entre hace `days` naturales y hoy. Se busca la última barra con
 * fecha <= objetivo, porque un día concreto puede caer en fin de semana. */
static double ret_over(const Bar *b, size_t n, int days)
{
    if (n < 2) return NA;
    Date target = b[n - 1].d - days;
    size_t i = n - 1;
    while (i > 0 && b[i].d > target) i--;
    if (i == n - 1) return NA;
    double p0 = b[i].adj_close, p1 = b[n - 1].adj_close;
    if (!(p0 > 0) || !(p1 > 0)) return NA;
    return p1 / p0 - 1.0;
}

static void price_stats(const Bar *b, size_t n, Holding *h)
{
    h->ret_1m = h->ret_3m = h->ret_12m = h->mom_12_1 = NA;
    h->volatility = h->max_dd = h->from_52w_high = NA;
    h->years_history = 0;
    if (n < 30) return;

    h->ret_1m  = ret_over(b, n, 30);
    h->ret_3m  = ret_over(b, n, 91);
    h->ret_12m = ret_over(b, n, 365);

    /* Momentum 12-1: el último mes se excluye porque tiende a revertir. */
    double r12 = ret_over(b, n, 365), r1 = ret_over(b, n, 30);
    if (!IS_NA(r12) && !IS_NA(r1) && (1.0 + r1) != 0)
        h->mom_12_1 = (1.0 + r12) / (1.0 + r1) - 1.0;

    double days = (double)(b[n - 1].d - b[0].d);
    h->years_history = (int)(days / 365.25 + 0.5);

    /* Volatilidad y peor caída sobre los últimos tres años como mucho: una
     * caída de hace diez años dice poco del riesgo de hoy. */
    size_t from = n > 756 ? n - 756 : 0;
    double sum = 0, sum2 = 0, peak = b[from].adj_close, worst = 0;
    size_t k = 0;
    for (size_t i = from + 1; i < n; i++) {
        double p0 = b[i - 1].adj_close, p1 = b[i].adj_close;
        if (p0 > 0 && p1 > 0) { double r = log(p1 / p0); sum += r; sum2 += r * r; k++; }
        if (p1 > peak) peak = p1;
        if (peak > 0) { double dd = (p1 - peak) / peak; if (dd < worst) worst = dd; }
    }
    if (k > 2) {
        double mean = sum / (double)k;
        double var = (sum2 - (double)k * mean * mean) / (double)(k - 1);
        if (var > 0) h->volatility = sqrt(var) * sqrt(252.0);
    }
    h->max_dd = worst;

    /* Distancia al máximo del último año: dice si compras cerca de techo o
     * tras una caída, que es información distinta de la rentabilidad. */
    Date year_ago = b[n - 1].d - 365;
    double hi = 0;
    for (size_t i = 0; i < n; i++)
        if (b[i].d >= year_ago && b[i].adj_close > hi) hi = b[i].adj_close;
    if (hi > 0) h->from_52w_high = b[n - 1].adj_close / hi - 1.0;
}

/* ----------------------------------------------------------------- juicio --- */

static void judge(Holding *h, size_t n_positions)
{
    bool is_fund = h->kind[0] == 'e';

    /* Lo primero y más importante: cuánto pesa esto en TU cartera. Es el dato
     * que más determina tu resultado y el que menos se mira. */
    if (h->weight >= 0.95 && n_positions <= 1) {
        add_con(h, "Es el 100%% de tu cartera. Tu resultado ES el resultado de esta "
                   "unica posicion: si le va mal, no hay nada que lo compense.");
    } else if (h->weight > 0.30) {
        add_con(h, "Pesa el %.0f%% de la cartera. Por encima del 30%% una sola posicion "
                   "decide tu resultado; el diseno apunta a que ninguna pase del 10-15%%.",
                h->weight * 100.0);
    } else if (h->weight > 0.15) {
        add_con(h, "Pesa el %.0f%% de la cartera, por encima del 15%% que el sistema "
                   "considera prudente para una sola posicion.", h->weight * 100.0);
    } else if (h->weight < 0.02 && h->market_value > 0) {
        add_con(h, "Pesa el %.1f%% de la cartera: aunque se duplique, apenas cambia tu "
                   "resultado. Una posicion tan pequena da trabajo y sensacion de estar "
                   "invertido, pero no mueve la aguja.", h->weight * 100.0);
    }

    if (is_fund && strcmp(h->role, "sector") == 0)
        add_con(h, "Es una apuesta sectorial concentrada, no diversificacion. Te obliga a "
                   "acertar dos cosas: que ese sector lo haga bien Y cuando entrar y salir.");
    else if (is_fund && strcmp(h->role, "nucleo") == 0)
        add_pro(h, "Es un fondo de mercado amplio: no dependes de ninguna empresa concreta.");
    else if (is_fund && strcmp(h->role, "real") == 0)
        add_con(h, "Es un activo real: no genera beneficios ni dividendos, solo cambia de "
                   "precio. Su papel es cubrir, no rendir.");

    if (is_fund && !IS_NA(h->expense_ratio)) {
        if (h->expense_ratio >= 0.0040)
            add_con(h, "Coste del %.2f%% al anio: %.0f EUR por cada 10.000 invertidos. "
                       "Alto; un indexado amplio cuesta diez veces menos.",
                    h->expense_ratio * 100.0, h->expense_ratio * 10000.0);
        else if (h->expense_ratio <= 0.0010)
            add_pro(h, "Coste minimo: %.2f%% al anio.", h->expense_ratio * 100.0);
    }

    /* Comportamiento. No predice nada, pero dice qué has tenido que aguantar. */
    if (!IS_NA(h->volatility)) {
        if (h->volatility > 0.35)
            add_con(h, "Muy volatil: %.0f%% anualizado. Moverse un %.0f%% arriba y abajo en "
                       "un anio es lo normal aqui, no una anomalia.",
                    h->volatility * 100.0, h->volatility * 100.0);
        else if (h->volatility < 0.18)
            add_pro(h, "Tranquila: volatilidad del %.0f%% anual.", h->volatility * 100.0);
    }
    if (!IS_NA(h->max_dd) && h->max_dd < -0.35)
        add_con(h, "En los ultimos anios llego a caer un %.0f%% desde su maximo. Esa es la "
                   "caida que tienes que poder aguantar sin vender.", h->max_dd * 100.0);

    if (!IS_NA(h->ret_12m)) {
        if (h->ret_12m > 0.25)
            add_pro(h, "Lleva %+.0f%% en doce meses.", h->ret_12m * 100.0);
        else if (h->ret_12m < -0.15)
            add_con(h, "Lleva %+.0f%% en doce meses: el mercado no le esta dando la razon.",
                    h->ret_12m * 100.0);
    }
    if (!IS_NA(h->from_52w_high)) {
        if (h->from_52w_high > -0.02)
            add_con(h, "Esta en maximos de doce meses. No es motivo para vender, pero "
                       "ampliar aqui es comprar caro respecto a todo el ultimo anio.");
        else if (h->from_52w_high < -0.25)
            add_pro(h, "Esta un %.0f%% por debajo de su maximo del ultimo anio.",
                    h->from_52w_high * 100.0);
    }

    /* Tu posición concreta: ganancia, tiempo y coste fiscal de deshacerla. */
    if (!IS_NA(h->gain_pct)) {
        if (h->gain_pct > 0)
            add_pro(h, "Vas ganando un %+.1f%% (%.2f EUR) desde que la compraste hace "
                       "%d dias.", h->gain_pct * 100.0,
                    (double)h->unrealized / 100.0, h->days_held);
        else
            add_con(h, "Vas perdiendo un %.1f%% (%.2f EUR) desde que la compraste hace "
                       "%d dias.", h->gain_pct * 100.0,
                    (double)h->unrealized / 100.0, h->days_held);
    }
    if (h->tax_if_sold > 0)
        add_con(h, "Venderla entera realizaria %.2f EUR de impuesto. Ese dinero deja de "
                   "componer: es el coste real de cambiar de idea.",
                (double)h->tax_if_sold / 100.0);
    else if (h->unrealized < 0)
        add_pro(h, "Si vendieras en perdidas, esas minusvalias compensan plusvalias de "
                   "otras ventas del mismo ejercicio y de los cuatro siguientes.");

    /* Fundamentales, sólo si el instrumento los tiene. */
    if (h->scored) {
        if (!IS_NA(h->quality) && h->quality >= 0.6 && !IS_NA(h->roic))
            add_pro(h, "Negocio de calidad: ROIC del %.1f%% frente al %.1f%% de la mediana "
                       "de su sector.", h->roic * 100.0, h->roic_sector * 100.0);
        else if (!IS_NA(h->quality) && h->quality < 0.30)
            add_con(h, "Calidad en el decil bajo de su sector: el patron clasico de la "
                       "trampa de valor.");
        if (!IS_NA(h->value) && h->value < 0.25 && !IS_NA(h->ev_ebit))
            add_con(h, "Cara para su sector: EV/EBIT de %.1fx contra %.1fx de mediana.",
                    h->ev_ebit, h->ev_ebit_sector);
        else if (!IS_NA(h->value) && h->value >= 0.65 && !IS_NA(h->ev_ebit))
            add_pro(h, "Barata para su sector: EV/EBIT de %.1fx contra %.1fx de mediana.",
                    h->ev_ebit, h->ev_ebit_sector);
        if (h->f_score >= 7)
            add_pro(h, "Piotroski %d/9: sus fundamentales han mejorado el ultimo ejercicio.",
                    h->f_score);
        else if (h->f_score >= 0 && h->f_score <= 3)
            add_con(h, "Piotroski %d/9: sus fundamentales han empeorado.", h->f_score);
    }

    /* --- El veredicto ---
     *
     * Las reglas son pocas y a propósito: cada una tiene que poder explicarse
     * en una frase, porque el usuario va a leer esa frase. */
    int score = 50;
    if (h->scored && !IS_NA(h->score_pct)) score = (int)(h->score_pct * 100.0);

    if (h->weight > 0.30 && n_positions > 1) {
        h->verdict = HOLD_TRIM;
        score -= 10;
    } else if (h->scored && !IS_NA(h->score_pct) && h->score_pct < 0.25) {
        h->verdict = HOLD_SELL;
    } else if (h->weight >= 0.95 && n_positions <= 1) {
        /* Con una sola posición no tiene sentido recortarla "por peso": lo que
         * falta es lo OTRO. Se mantiene y el aviso va a la cartera entera. */
        h->verdict = HOLD_KEEP;
    } else if (!IS_NA(h->from_52w_high) && h->from_52w_high > -0.02 &&
               !IS_NA(h->volatility) && h->volatility > 0.35) {
        h->verdict = HOLD_WATCH;
    } else if (h->weight < 0.10 && h->n_cons <= h->n_pros) {
        h->verdict = HOLD_ADD;
    } else {
        h->verdict = HOLD_KEEP;
    }

    if (score < 0) score = 0;
    if (score > 100) score = 100;
    h->conviction = score;

    /* Con qué se ha juzgado: si el sistema no ha podido mirar las cuentas, hay
     * que decirlo, no disimularlo. */
    if (h->scored)
        snprintf(h->judged_on, sizeof h->judged_on,
                 "Cuentas trimestrales de la SEC + precios + tu posicion y tus impuestos.");
    else if (is_fund)
        snprintf(h->judged_on, sizeof h->judged_on,
                 "Precios, coste del fondo, y tu posicion. Un fondo no tiene cuentas que "
                 "analizar: no existe su ROIC.");
    else
        snprintf(h->judged_on, sizeof h->judged_on,
                 "Solo precios y tu posicion: de este instrumento no hay cuentas cargadas, "
                 "asi que NO se ha podido valorar el negocio.");

    switch (h->verdict) {
    case HOLD_ADD:
        snprintf(h->headline, sizeof h->headline,
                 "Puedes ampliar. Pesa poco (%.1f%%) y no hay nada en los datos que lo "
                 "desaconseje.", h->weight * 100.0);
        break;
    case HOLD_TRIM:
        snprintf(h->headline, sizeof h->headline,
                 "Recorta. Con el %.0f%% de la cartera, esta posicion decide tu resultado "
                 "ella sola.", h->weight * 100.0);
        break;
    case HOLD_SELL:
        snprintf(h->headline, sizeof h->headline,
                 "Sal. Puntua en el %.0f%% mas bajo de su sector: la razon para tenerla "
                 "ya no esta en los numeros.", h->score_pct * 100.0);
        break;
    case HOLD_WATCH:
        snprintf(h->headline, sizeof h->headline,
                 "Mantener, pero no ampliar ahora: esta en maximos del anio y se mueve un "
                 "%.0f%% anual. Ampliar aqui es comprar en el peor punto del ultimo anio.",
                 IS_NA(h->volatility) ? 0.0 : h->volatility * 100.0);
        break;
    default:
        if (h->weight >= 0.95 && n_positions <= 1)
            /* Decir "el peso no pide tocarla" cuando es el 100%% de la cartera
             * seria contradecir sus propias pegas dos lineas mas abajo. Lo que
             * sobra no es esta posicion: lo que falta es todo lo demas. */
            snprintf(h->headline, sizeof h->headline,
                     "Mantenla, pero no es una cartera. Es tu unica posicion: lo que hay "
                     "que arreglar no es esto, es que no hay nada mas.");
        else
            snprintf(h->headline, sizeof h->headline,
                     "Mantener. Ni los datos ni el peso (%.1f%%) piden tocarla.",
                     h->weight * 100.0);
    }
}

/* ------------------------------------------------------------------ plan --- */

Err holdings_review(Arena *a, Db *db, Date as_of, Cents new_cash,
                    HoldingsReview *out)
{
    memset(out, 0, sizeof *out);
    out->portfolio_vol = NA;

    Portfolio pf;
    TRY(book_build(a, db, as_of, &pf));

    /* Si las compras registradas superan a las aportaciones, el efectivo sale
     * negativo. Eso no es una deuda: es que faltan DEPOSIT por registrar. Un
     * total de 4,65 EUR cuando tienes 49,95 invertidos no es un matiz contable,
     * es un numero que hace desconfiar de todo lo demas. */
    out->cash = pf.cash > 0 ? pf.cash : 0;
    out->invested = pf.market_value;
    out->total_value = pf.market_value + out->cash;
    bool cash_missing = pf.cash < 0;
    out->total_unrealized_pct = pf.cost_basis > 0
        ? (double)pf.unrealized / (double)pf.cost_basis : NA;

    if (pf.n == 0) {
        snprintf(out->headline, sizeof out->headline,
                 "No tienes ninguna posicion registrada.");
        add_note(out, "Registra lo que ya tengas para que el sistema pueda decirte que "
                      "hacer con ello: sin eso solo puede darte ideas de entrada.");
        return OK;
    }

    /* El universo puntuado, para enriquecer las posiciones que sean empresas
     * analizables. Si falla, no pasa nada: se juzga con precios. */
    UniverseFilters uf;
    universe_default_filters(&uf);
    Universe u;
    FactorScore *fs = NULL;
    bool have_universe = false;
    if (universe_build(a, db, as_of, &uf, "SPY", &u) == OK && u.n_cand > 0) {
        fs = ARENA_ARR(a, FactorScore, u.n_cand);
        FactorWeights fw;
        factor_default_weights(&fw);
        if (fs && factor_score_all(a, u.cand, u.n_cand, &fw, fs) == OK)
            have_universe = true;
    }

    TaxScale scale;
    tax_es_default_scale(&scale);

    Holding *v = ARENA_ARR(a, Holding, pf.n);
    if (!v) return ERR_MEM;

    for (size_t i = 0; i < pf.n; i++) {
        const PosView *p = &pf.pos[i];
        Holding *h = &v[i];
        memset(h, 0, sizeof *h);
        h->expense_ratio = NA;
        h->gain_pct = NA;
        h->score_pct = h->value = h->quality = h->momentum = NA;
        h->lowvol = h->growth = h->ev_ebit = h->ev_ebit_sector = NA;
        h->roic = h->roic_sector = NA;
        h->f_score = -1;

        snprintf(h->ticker, sizeof h->ticker, "%s", p->ticker);
        snprintf(h->name, sizeof h->name, "%s", p->name[0] ? p->name : p->ticker);
        snprintf(h->sector, sizeof h->sector, "%s", p->sector);
        h->qty = lots_qty(&p->lots);
        h->cost_avg = lots_avg_cost(&p->lots);
        h->cost_basis = lots_cost_basis(&p->lots);
        h->price = p->price;
        h->market_value = p->market_value;
        h->unrealized = p->unrealized;
        h->weight = p->weight;
        if (h->cost_basis > 0)
            h->gain_pct = (double)h->unrealized / (double)h->cost_basis;

        Instrument in;
        if (db_instrument_get(db, p->instrument_id, &in) == OK) {
            snprintf(h->kind, sizeof h->kind, "%s", in.kind);
            db_instrument_fund(db, p->instrument_id, &h->expense_ratio,
                               h->role, sizeof h->role, h->domicile, sizeof h->domicile,
                               h->coverage, sizeof h->coverage);
        }

        Bar *bars = NULL;
        size_t nb = 0;
        if (db_price_load(db, a, p->instrument_id, 0, as_of, &bars, &nb) == OK && nb > 0)
            price_stats(bars, nb, h);

        /* Impuesto de deshacer la posicion entera, con los lotes FIFO reales. */
        SaleCost sc;
        tax_sale_cost(&scale, &p->lots, h->qty, h->price, 0, 0.0, 0, 0, false, &sc);
        h->tax_if_sold = sc.tax_due;

        h->days_held = 0;
        if (pf.first_tx > 0 && p->price_date > 0) {
            /* days_held_max del libro de lotes es lo correcto, pero basta con
             * la fecha del lote mas antiguo vivo. */
            h->days_held = (int)(pf.as_of - p->lots.lot[0].d);
            if (h->days_held < 0) h->days_held = 0;
        }

        if (have_universe) {
            for (size_t j = 0; j < u.n_cand; j++) {
                if (u.cand[j].instrument_id != p->instrument_id) continue;
                h->scored = true;
                h->score_pct = (double)fs[j].percentile / 100.0;
                h->value = fs[j].value;       h->quality = fs[j].quality;
                h->momentum = fs[j].momentum; h->lowvol = fs[j].lowvol;
                h->growth = fs[j].growth;
                h->ev_ebit = u.cand[j].ev_ebit;
                h->roic = u.cand[j].roic;
                h->f_score = u.cand[j].f_score;
                break;
            }
        }

        judge(h, pf.n);

        /* Si hay dinero nuevo y toca ampliar, se dice cuanto en acciones. */
        if (h->verdict == HOLD_ADD && new_cash > 0 && h->price > 0) {
            double q = floor((double)new_cash / (double)h->price);
            if (q >= 1) {
                h->qty_action = q;
                h->amount_action = (Cents)llround(q * (double)h->price);
            }
        }

        switch (h->verdict) {
        case HOLD_ADD:   out->n_add++;   break;
        case HOLD_TRIM:  out->n_trim++;  break;
        case HOLD_SELL:  out->n_sell++;  break;
        case HOLD_WATCH: out->n_watch++; break;
        default:         out->n_keep++;  break;
        }
    }

    out->item = v;
    out->n = pf.n;

    /* --- Diagnostico de la cartera entera --- */
    if (pf.n == 1) {
        snprintf(out->headline, sizeof out->headline,
                 "Tienes UNA sola posicion: %s, %.2f EUR. Todo tu resultado depende de "
                 "ella.", v[0].ticker, (double)v[0].market_value / 100.0);
        add_note(out, "El problema de tu cartera hoy no es QUE tienes, es CUANTO tienes y "
                      "en cuantas cosas. Con una sola posicion no hay nada que compense "
                      "un mal anio de ese activo.");
        if (cash_missing)
            add_note(out, "No has registrado el ingreso de dinero, solo la compra. El "
                          "efectivo sale negativo y no cuadra. Registralo con: "
                          "invest tx add DEPOSIT --date 2026-04-27 --price %.2f",
                     (double)(-pf.cash) / 100.0);
    } else {
        snprintf(out->headline, sizeof out->headline,
                 "%zu posiciones, %.2f EUR invertidos (%+.1f%%). El modelo propone: "
                 "ampliar %zu, mantener %zu, recortar %zu, salir de %zu.",
                 pf.n, (double)pf.market_value / 100.0,
                 IS_NA(out->total_unrealized_pct) ? 0.0 : out->total_unrealized_pct * 100.0,
                 out->n_add, out->n_keep, out->n_trim, out->n_sell);
        if (pf.n < 10)
            add_note(out, "Con %zu posiciones la diversificacion es limitada. El diseno "
                          "apunta a entre 15 y 30, o a un fondo indexado amplio que ya "
                          "las trae dentro.", pf.n);
    }

    /* Concentracion sectorial. */
    for (size_t i = 0; i < pf.n; i++) {
        if (v[i].weight <= 0.30 || pf.n <= 1) continue;
        add_note(out, "%s pesa el %.0f%% de la cartera. Una sola posicion por encima del "
                      "30%% convierte tu resultado en la historia de ese activo.",
                 v[i].ticker, v[i].weight * 100.0);
    }

    if (pf.cash > pf.total_value / 4 && pf.total_value > 0)
        add_note(out, "Tienes %.2f EUR sin invertir, el %.0f%% del total. El efectivo no "
                      "es gratis: pierde poder adquisitivo con la inflacion.",
                 (double)pf.cash / 100.0,
                 100.0 * (double)pf.cash / (double)pf.total_value);

    return OK;
}
