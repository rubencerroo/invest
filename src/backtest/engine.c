#include "engine.h"
#include "../analytics/stats.h"
#include "../core/log.h"
#include "../core/vec.h"
#include "../portfolio/tax_es.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Retardo de seguridad ENCIMA del point-in-time de los datos.
 *
 * Aunque `filed` ya garantiza que no se usa nada sin publicar, un filing que
 * aparece en EDGAR a las 18:00 no estaba disponible para operar ese día. Tres
 * días naturales cubren eso y el desfase entre mercados. Es barato y elimina
 * toda una familia de fugas sutiles. */
#define SAFETY_LAG_DAYS 3

void bt_default_config(BacktestConfig *c)
{
    memset(c, 0, sizeof *c);
    c->rebalance_months = 3;
    c->method = OPT_INVVOL;
    c->top_n = 15;
    c->max_weight = 0.10;
    c->initial_capital = 10000000;   /* 100.000 EUR */
    costs_default(&c->costs);
    factor_default_weights(&c->factors);
    universe_default_filters(&c->filters);
    c->band_absolute = 0.02;
    c->band_relative = 0.25;
    c->use_bands = true;
    c->keep_rank_multiple = 2.0;
    c->use_selection_hysteresis = true;
    c->signal_lag_days = 0;
    c->random_scores = false;
    c->seed = 20260918u;
}

/* PRNG propio: `rand()` no es reproducible entre plataformas, y un backtest
 * que no se puede reproducir no sirve para comparar nada. */
typedef struct { unsigned long long s; } Rng;
static void rng_init(Rng *r, unsigned seed) { r->s = seed ? seed : 1; }
static double rng_next(Rng *r)
{
    r->s ^= r->s << 13; r->s ^= r->s >> 7; r->s ^= r->s << 17;
    return (double)((r->s >> 11) & 0x1FFFFFFFFFFFFFULL) / 9007199254740992.0;
}

/* Posición simulada. */
typedef struct {
    int64_t id;
    char    ticker[24];
    LotBook lots;
    Cents   last_price;
} SimPos;

typedef struct {
    SimPos *p;
    size_t  n, cap;
    Cents   cash;
    Cents   realized_ytd;     /* para el tramo fiscal del año en curso */
    int     year;
    /* El libro vive TODO el backtest, mientras que la arena del bucle se
     * libera en cada rebalanceo. Mezclar los dos ciclos de vida hacia que las
     * posiciones se convirtieran en basura despues del primer trimestre, y la
     * curva de capital salia sin sentido en vez de fallar de forma visible.
     * Cada cosa en la arena que dura lo que ella. */
    Arena   mem;
} SimBook;

static SimPos *sim_find(SimBook *b, int64_t id)
{
    for (size_t i = 0; i < b->n; i++) if (b->p[i].id == id) return &b->p[i];
    return NULL;
}

static SimPos *sim_add(SimBook *b, int64_t id, const char *ticker)
{
    if (b->n >= b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 64;
        SimPos *np = ARENA_ARR(&b->mem, SimPos, ncap);
        if (!np) return NULL;
        if (b->p) memcpy(np, b->p, b->n * sizeof(SimPos));
        b->p = np;
        b->cap = ncap;
    }
    SimPos *p = &b->p[b->n++];
    memset(p, 0, sizeof *p);
    p->id = id;
    snprintf(p->ticker, sizeof p->ticker, "%s", ticker);
    lots_init(&p->lots);
    return p;
}

/* Cache de precios en memoria.
 *
 * Sin esto el backtest consulta la base una vez por posicion y por dia: 1.900
 * sesiones x 10 posiciones son 19.000 consultas, y el backtest tardaba casi
 * dos minutos. Cargando cada serie una sola vez y buscando por biseccion baja
 * a segundos, que es la diferencia entre poder iterar sobre el modelo y no. */
typedef struct {
    int64_t id;
    Bar    *bars;
    size_t  n;
} PriceSeries;

typedef struct {
    PriceSeries *s;
    size_t n, cap;
    /* Arena PROPIA, no la del bucle.
     *
     * `do_rebalance` marca y libera la arena principal en cada llamada, asi que
     * si la cache reservara ahi sus series quedarian colgando en cuanto
     * terminara el primer rebalanceo. El sintoma fue un segfault; la causa, dos
     * ciclos de vida distintos compartiendo memoria. */
    Arena cache;
    Db *db;
} PriceCache;

static const PriceSeries *pc_get(PriceCache *pc, int64_t id)
{
    for (size_t i = 0; i < pc->n; i++) if (pc->s[i].id == id) return &pc->s[i];

    if (pc->n >= pc->cap) {
        size_t ncap = pc->cap ? pc->cap * 2 : 128;
        PriceSeries *ns = ARENA_ARR(&pc->cache, PriceSeries, ncap);
        if (!ns) return NULL;
        if (pc->s) memcpy(ns, pc->s, pc->n * sizeof(PriceSeries));
        pc->s = ns;
        pc->cap = ncap;
    }
    PriceSeries *ps = &pc->s[pc->n++];
    ps->id = id;
    ps->bars = NULL;
    ps->n = 0;
    db_price_load(pc->db, &pc->cache, id, 0, 0, &ps->bars, &ps->n);
    return ps;
}

/* Indice de la ultima barra con fecha <= d, por biseccion. -1 si no hay. */
static long pc_index_le(const PriceSeries *ps, Date d)
{
    if (!ps || ps->n == 0 || ps->bars[0].d > d) return -1;
    long lo = 0, hi = (long)ps->n - 1, best = -1;
    while (lo <= hi) {
        long mid = (lo + hi) / 2;
        if (ps->bars[mid].d <= d) { best = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    return best;
}

/* Precio de ejecución: el cierre de la PRIMERA sesión posterior a la fecha de
 * señal. Ejecutar al cierre del propio día de la señal es la fuga de futuro
 * más común y más silenciosa. */
static Cents exec_price(PriceCache *pc, int64_t id, Date signal_date)
{
    const PriceSeries *ps = pc_get(pc, id);
    if (!ps || ps->n == 0) return 0;
    long i = pc_index_le(ps, signal_date);
    long nxt = i + 1;
    if (nxt < 0 || nxt >= (long)ps->n) return 0;
    /* Si la siguiente sesion esta a mas de dos semanas, el valor dejo de
     * cotizar: no se puede ejecutar nada. */
    if (date_diff_days(ps->bars[nxt].d, signal_date) > 14) return 0;
    return (Cents)llround(ps->bars[nxt].close * 100.0);
}

static Cents price_on(PriceCache *pc, int64_t id, Date d)
{
    const PriceSeries *ps = pc_get(pc, id);
    long i = pc_index_le(ps, d);
    if (i < 0) return 0;
    return (Cents)llround(ps->bars[i].close * 100.0);
}

static Cents sim_value(SimBook *b)
{
    Cents v = b->cash;
    for (size_t i = 0; i < b->n; i++)
        v += (Cents)llround(lots_qty(&b->p[i].lots) * (double)b->p[i].last_price);
    return v;
}

/* --------------------------------------------------------- rebalanceo --- */

typedef struct {
    int64_t id;
    char    ticker[24];
    double  target;
} Target;

/* Acumuladores de acierto/fallo. Viven aparte de TradeStats porque ahi se
 * guardan medias ya calculadas y aqui hacen falta las sumas. */
typedef struct {
    double sum_win, sum_loss;    /* rentabilidades, en tanto por uno */
    double sum_days;
    size_t n_win, n_loss, n_closed;
    size_t n_beat, n_lag;
    double best, worst;
} TradeAcc;

static void trade_record(TradeAcc *ta, PriceCache *pc, int64_t bench_id,
                         const SaleResult *sr, Date sale_date)
{
    if (sr->cost_basis <= 0) return;

    double ret = (double)sr->gain / (double)sr->cost_basis;
    ta->n_closed++;
    ta->sum_days += (double)(sr->days_held_min + sr->days_held_max) / 2.0;
    if (ret >= 0) { ta->n_win++;  ta->sum_win  += ret; }
    else          { ta->n_loss++; ta->sum_loss += -ret; }
    if (ta->n_closed == 1 || ret > ta->best)  ta->best  = ret;
    if (ta->n_closed == 1 || ret < ta->worst) ta->worst = ret;

    /* ¿Lo hizo mejor que haber tenido el indice ese mismo tiempo? Se compara
     * contra la ventana de tenencia real, no contra el periodo entero. */
    if (bench_id <= 0) return;
    int held = (sr->days_held_min + sr->days_held_max) / 2;
    if (held <= 0) return;
    Cents b_now = price_on(pc, bench_id, sale_date);
    Cents b_then = price_on(pc, bench_id, sale_date - held);
    if (b_now <= 0 || b_then <= 0) return;
    double bret = (double)(b_now - b_then) / (double)b_then;
    if (ret > bret) ta->n_beat++; else ta->n_lag++;
}

static Err do_rebalance(Arena *a, Db *db, const BacktestConfig *cfg, SimBook *book,
                        PriceCache *pc, const char *bench_ticker, int64_t bench_id,
                        TradeAcc *ta,
                        Date signal_date, const TaxScale *scale, Rng *rng,
                        BacktestResult *res, double *turnover_out)
{
    *turnover_out = 0;
    size_t mark = arena_mark(a);

    /* 1. Universo y score EN ESA FECHA, con el retardo de seguridad. */
    Date as_of = signal_date - SAFETY_LAG_DAYS - cfg->signal_lag_days;

    Universe u;
    Err e = universe_build(a, db, as_of, &cfg->filters, bench_ticker, &u);
    if (e != OK || u.n_cand < 2) { arena_release(a, mark); return OK; }

    FactorScore *fs = ARENA_ARR(a, FactorScore, u.n_cand);
    if (!fs) { arena_release(a, mark); return ERR_MEM; }
    e = factor_score_all(a, u.cand, u.n_cand, &cfg->factors, fs);
    if (e != OK) { arena_release(a, mark); return e; }

    /* Control aleatorio: mismas restricciones, misma construccion, pero la
     * senal es ruido. Si la estrategia real no bate a esto, no hay senal. */
    if (cfg->random_scores) {
        for (size_t i = 0; i < u.n_cand; i++) {
            fs[i].composite = rng_next(rng);
            fs[i].eligible = true;
            fs[i].percentile = (int)(fs[i].composite * 100);
        }
        /* Recalcular el ranking con los scores aleatorios. */
        for (size_t i = 0; i < u.n_cand; i++) {
            int rank = 1;
            for (size_t j = 0; j < u.n_cand; j++)
                if (fs[j].composite > fs[i].composite) rank++;
            fs[i].rank = rank;
        }
    }

    /* 2. Seleccionar. Primero se CONSERVAN las posiciones que sigan siendo
     * razonables, y solo despues se rellenan los huecos con nombres nuevos.
     * El orden importa: seleccionar el top N a pelo y vender todo lo demas es
     * lo que disparaba la rotacion. */
    size_t *pick = ARENA_ARR(a, size_t, u.n_cand);
    bool *taken = ARENA_ARR(a, bool, u.n_cand);
    if (!pick || !taken) { arena_release(a, mark); return ERR_MEM; }
    size_t npick = 0;

    int keep_rank = cfg->use_selection_hysteresis
        ? (int)lround((double)cfg->top_n * cfg->keep_rank_multiple)
        : cfg->top_n;

    if (cfg->use_selection_hysteresis) {
        for (size_t x = 0; x < book->n && (int)npick < cfg->top_n; x++) {
            if (lots_qty(&book->p[x].lots) <= 0) continue;
            for (size_t i = 0; i < u.n_cand; i++) {
                if (u.cand[i].instrument_id != book->p[x].id) continue;
                if (!fs[i].eligible || fs[i].rank > keep_rank) break;
                pick[npick++] = i;
                taken[i] = true;
                break;
            }
        }
    }

    for (int rank = 1; rank <= (int)u.n_cand && (int)npick < cfg->top_n; rank++)
        for (size_t i = 0; i < u.n_cand; i++)
            if (fs[i].rank == rank && fs[i].eligible && !taken[i]) {
                pick[npick++] = i;
                taken[i] = true;
                break;
            }
    if (npick < 2) { arena_release(a, mark); return OK; }

    /* 3. Covarianza con datos hasta la fecha de señal, nunca posteriores. */
    RetSeries *series = ARENA_ARR(a, RetSeries, npick);
    int *sect = ARENA_ARR(a, int, npick);
    double *expected = ARENA_ARR(a, double, npick);
    size_t *kept = ARENA_ARR(a, size_t, npick);
    if (!series || !sect || !expected || !kept) { arena_release(a, mark); return ERR_MEM; }

    size_t k = 0;
    for (size_t i = 0; i < npick; i++) {
        const Candidate *c = &u.cand[pick[i]];
        Bar *bars = NULL;
        size_t nb = 0;
        if (db_price_load(db, a, c->instrument_id, 0, as_of, &bars, &nb) != OK || nb < 260)
            continue;
        if (ret_build(a, bars, nb, &series[k], NULL) != OK) continue;
        sect[k] = (int)c->sector;
        expected[k] = (fs[pick[i]].composite - 0.5) * 0.04;
        kept[k] = pick[i];
        k++;
    }
    if (k < 2) { arena_release(a, mark); return OK; }

    CovMatrix cov;
    if (cov_build(a, series, k, true, COV_DEFAULT_LOOKBACK, &cov) != OK) {
        arena_release(a, mark);
        return OK;
    }

    OptConstraints oc;
    opt_default_constraints(&oc);
    oc.max_weight = cfg->max_weight;
    oc.min_weight = 0.01;

    double *w = ARENA_ARR(a, double, k);
    if (!w || opt_weights(a, cfg->method, &cov, expected, sect, &oc, w) != OK) {
        arena_release(a, mark);
        return OK;
    }

    Target *tg = ARENA_ARR(a, Target, k);
    if (!tg) { arena_release(a, mark); return ERR_MEM; }
    for (size_t i = 0; i < k; i++) {
        tg[i].id = u.cand[kept[i]].instrument_id;
        snprintf(tg[i].ticker, sizeof tg[i].ticker, "%s", u.cand[kept[i]].ticker);
        tg[i].target = w[i];
    }

    /* 4. Valorar la cartera a la fecha de señal y ejecutar al día siguiente. */
    for (size_t i = 0; i < book->n; i++) {
        Cents px = price_on(pc, book->p[i].id, signal_date);
        if (px > 0) book->p[i].last_price = px;
    }
    Cents total = sim_value(book);
    if (total <= 0) { arena_release(a, mark); return OK; }

    Cents moved = 0;

    /* 4a. Ventas primero: liberan caja para las compras. */
    for (size_t i = 0; i < book->n; i++) {
        SimPos *p = &book->p[i];
        double qty = lots_qty(&p->lots);
        if (qty <= 0) continue;

        double tgt = 0;
        for (size_t j = 0; j < k; j++) if (tg[j].id == p->id) { tgt = tg[j].target; break; }

        Cents px = exec_price(pc, p->id, signal_date);
        if (px <= 0) continue;

        Cents cur_val = (Cents)llround(qty * (double)px);
        Cents tgt_val = (Cents)llround(tgt * (double)total);
        if (cur_val <= tgt_val) continue;

        /* Banda: no perseguir el peso objetivo al decimal. Hay que superar a la
         * vez la desviacion absoluta y la relativa. */
        if (cfg->use_bands) {
            double w_cur = (double)cur_val / (double)total;
            double drift = w_cur - tgt;
            if (drift < cfg->band_absolute) continue;
            if (tgt > 0 && drift / tgt < cfg->band_relative) continue;
        }

        double sell_qty = floor((double)(cur_val - tgt_val) / (double)px);
        if (sell_qty < 1) continue;
        if (sell_qty > qty) sell_qty = qty;

        Cents value = (Cents)llround(sell_qty * (double)px);
        Cents cost = costs_sell(&cfg->costs, value);

        SaleResult sr;
        if (lots_sell(&p->lots, signal_date, sell_qty, px, cost, &sr) != OK) continue;

        Cents tax = 0;
        if (cfg->costs.apply_taxes && sr.gain > 0)
            tax = tax_on_gain(scale, sr.gain, 0, book->realized_ytd);
        book->realized_ytd += sr.gain > 0 ? sr.gain : 0;

        trade_record(ta, pc, bench_id, &sr, signal_date);

        book->cash += sr.proceeds - tax;
        res->total_costs += cost;
        res->total_taxes += tax;
        res->n_sells++;
        res->n_trades++;
        moved += value;
    }

    /* 4b. Compras. */
    for (size_t j = 0; j < k; j++) {
        Cents px = exec_price(pc, tg[j].id, signal_date);
        if (px <= 0) continue;

        SimPos *p = sim_find(book, tg[j].id);
        double have = p ? lots_qty(&p->lots) : 0;
        Cents cur_val = (Cents)llround(have * (double)px);
        Cents tgt_val = (Cents)llround(tg[j].target * (double)total);
        if (tgt_val <= cur_val) continue;

        if (cfg->use_bands && have > 0) {
            /* Ampliar una posicion que ya existe si merece la pena; dar de alta
             * una nueva siempre pasa, porque ahi el "drift" es el peso entero. */
            double w_cur = (double)cur_val / (double)total;
            double under = tg[j].target - w_cur;
            if (under < cfg->band_absolute) continue;
            if (tg[j].target > 0 && under / tg[j].target < cfg->band_relative) continue;
        }

        Cents want = tgt_val - cur_val;
        if (want > book->cash) want = book->cash;
        if (want <= 0) continue;

        Cents est_cost = costs_buy(&cfg->costs, want);
        double qty = floor((double)(want - est_cost) / (double)px);
        if (qty < 1) continue;

        Cents value = (Cents)llround(qty * (double)px);
        Cents cost = costs_buy(&cfg->costs, value);
        if (value + cost > book->cash) continue;

        if (!p) {
            p = sim_add(book, tg[j].id, tg[j].ticker);
            if (!p) { arena_release(a, mark); return ERR_MEM; }
        }
        if (lots_buy(&p->lots, signal_date, qty, px, cost) != OK) continue;

        p->last_price = px;
        book->cash -= value + cost;
        res->total_costs += cost;
        res->n_buys++;
        res->n_trades++;
        moved += value;
    }

    *turnover_out = total > 0 ? (double)moved / (double)total : 0.0;
    res->n_rebalances++;

    arena_release(a, mark);
    return OK;
}

/* ------------------------------------------------------------- bucle --- */

Err bt_run(Arena *a, Db *db, const BacktestConfig *cfg, const char *benchmark_ticker,
           BacktestResult *out)
{
    memset(out, 0, sizeof *out);
    if (cfg->from >= cfg->to) return err_setf(ERR_ARG, "rango de fechas vacio");

    bt_trial_count_increment(db, &out->trial_number);

    TaxScale scale;
    tax_es_default_scale(&scale);

    Rng rng;
    rng_init(&rng, cfg->seed);

    PriceCache pc;
    memset(&pc, 0, sizeof pc);
    pc.db = db;
    if (arena_init(&pc.cache, 512u << 20, "precios") != OK)
        return err_setf(ERR_MEM, "sin memoria para la cache de precios");

    SimBook book;
    memset(&book, 0, sizeof book);
    if (arena_init(&book.mem, 16u << 20, "libro") != OK) {
        arena_free(&pc.cache);
        return err_setf(ERR_MEM, "sin memoria para el libro simulado");
    }
    book.cash = cfg->initial_capital;
    book.year = date_year(cfg->from);

    /* Calendario: el mercado abre los días que hay precio del benchmark. Si no
     * hay benchmark, se usan días naturales sin fin de semana. */
    TradeAcc tacc;
    memset(&tacc, 0, sizeof tacc);
    int64_t bench_id = 0;
    Bar *bench_bars = NULL;
    size_t n_bench = 0;
    if (benchmark_ticker && db_instrument_id(db, benchmark_ticker, &bench_id) == OK)
        db_price_load(db, a, bench_id, cfg->from, cfg->to, &bench_bars, &n_bench);

    VEC(Date) days;
    vec_init(&days);
    if (n_bench > 1) {
        for (size_t i = 0; i < n_bench; i++)
            if (!vec_push(&days, bench_bars[i].d)) { vec_free(&days); return ERR_MEM; }
    } else {
        for (Date d = cfg->from; d <= cfg->to; d++)
            if (!date_is_weekend(d) && !vec_push(&days, d)) { vec_free(&days); return ERR_MEM; }
    }
    if (days.len < 30) {
        vec_free(&days);
        arena_free(&pc.cache);
        arena_free(&book.mem);
        return err_setf(ERR_DATA, "periodo sin sesiones");
    }

    double *eq = ARENA_ARR(a, double, days.len);
    Date   *ed = ARENA_ARR(a, Date, days.len);
    double *bq = ARENA_ARR(a, double, days.len);
    if (!eq || !ed || !bq) { vec_free(&days); arena_free(&pc.cache); arena_free(&book.mem); return ERR_MEM; }

    /* Benchmark: buy & hold comprado el primer día, con los mismos costes de
     * entrada. Comparar contra un indice sin costes seria hacer trampa al reves. */
    double bench_shares = 0;
    if (n_bench > 1) {
        Cents px = (Cents)llround(bench_bars[0].close * 100.0);
        Cents cost = costs_buy(&cfg->costs, cfg->initial_capital);
        if (px > 0) bench_shares = (double)(cfg->initial_capital - cost) / (double)px;
        out->has_benchmark = true;
    }

    Date next_rb = cfg->from;
    double turnover_sum = 0;
    size_t pos_sum = 0;

    for (size_t i = 0; i < days.len; i++) {
        Date d = days.data[i];

        /* Año fiscal nuevo: el tramo del ahorro se reinicia. */
        int y = date_year(d);
        if (y != book.year) { book.year = y; book.realized_ytd = 0; }

        if (d >= next_rb) {
            double tn = 0;
            Err e = do_rebalance(a, db, cfg, &book, &pc, benchmark_ticker, bench_id,
                                 &tacc, d, &scale, &rng, out, &tn);
            if (e != OK) { vec_free(&days); arena_free(&pc.cache); arena_free(&book.mem); return e; }
            turnover_sum += tn;
            next_rb = date_add_months(d, cfg->rebalance_months);
            size_t open_pos = 0;
            for (size_t x = 0; x < book.n; x++) if (lots_qty(&book.p[x].lots) > 0) open_pos++;
            pos_sum += open_pos;
            if (!cfg->quiet && out->n_rebalances % 8 == 0) {
                char db1[12];
                LOG_D("  %s  valor %.0f  posiciones %zu",
                      date_format(d, db1, sizeof db1),
                      (double)sim_value(&book) / 100.0, open_pos);
            }
        }

        /* Valoración diaria. */
        for (size_t x = 0; x < book.n; x++) {
            if (lots_qty(&book.p[x].lots) <= 0) continue;
            Cents px = price_on(&pc, book.p[x].id, d);
            if (px > 0) book.p[x].last_price = px;
        }
        ed[i] = d;
        eq[i] = (double)sim_value(&book) / 100.0;
        bq[i] = (n_bench > 1 && i < n_bench)
              ? bench_shares * bench_bars[i].close : NA;
    }

    out->equity.d = ed;
    out->equity.equity = eq;
    out->equity.n = days.len;
    out->first = ed[0];
    out->last = ed[days.len - 1];
    out->final_value = (Cents)llround(eq[days.len - 1] * 100.0);

    /* Volcado de las estadisticas de acierto. Se hace aqui, al final, porque
     * hasta ahora solo habia sumas. */
    {
        TradeStats *t = &out->trades;
        t->n_closed = tacc.n_closed;
        t->n_win = tacc.n_win;
        t->n_loss = tacc.n_loss;
        t->n_beat_bench = tacc.n_beat;
        t->n_lag_bench = tacc.n_lag;
        t->best = tacc.n_closed ? tacc.best : NA;
        t->worst = tacc.n_closed ? tacc.worst : NA;
        t->hit_rate = tacc.n_closed ? (double)tacc.n_win / (double)tacc.n_closed : NA;
        size_t nb = tacc.n_beat + tacc.n_lag;
        t->hit_rate_vs_bench = nb ? (double)tacc.n_beat / (double)nb : NA;
        t->avg_win  = tacc.n_win  ? tacc.sum_win  / (double)tacc.n_win  : NA;
        t->avg_loss = tacc.n_loss ? tacc.sum_loss / (double)tacc.n_loss : NA;
        t->avg_hold_days = tacc.n_closed ? tacc.sum_days / (double)tacc.n_closed : NA;
        t->profit_factor = tacc.sum_loss > 0 ? tacc.sum_win / tacc.sum_loss : NA;
        t->expectancy = tacc.n_closed
            ? (tacc.sum_win - tacc.sum_loss) / (double)tacc.n_closed : NA;
    }

    if (out->has_benchmark) {
        out->benchmark.d = ed;
        out->benchmark.equity = bq;
        out->benchmark.n = days.len < n_bench ? days.len : n_bench;
    }

    out->avg_turnover = out->n_rebalances ? turnover_sum / (double)out->n_rebalances : 0;
    double years = (double)date_diff_days(out->last, out->first) / 365.25;
    out->turnover_annual = years > 0 ? turnover_sum / years : 0;
    out->avg_positions = out->n_rebalances ? pos_sum / out->n_rebalances : 0;

    vec_free(&days);
    arena_free(&pc.cache);
    arena_free(&book.mem);
    return OK;
}
