#include "book.h"
#include "../core/log.h"
#include "../core/vec.h"

#include <sqlite3.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *const k_kind[TX__COUNT] = {
    "BUY", "SELL", "DIV", "FEE", "SPLIT", "DEPOSIT", "WITHDRAW"
};

const char *tx_kind_name(TxKind k)
{
    return (k >= 0 && k < TX__COUNT) ? k_kind[k] : "?";
}

TxKind tx_kind_parse(const char *s)
{
    if (!s) return TX__COUNT;
    for (int i = 0; i < TX__COUNT; i++) {
        const char *n = k_kind[i];
        size_t j = 0;
        for (; n[j] && s[j]; j++) {
            char a = s[j] >= 'a' && s[j] <= 'z' ? (char)(s[j] - 32) : s[j];
            if (a != n[j]) break;
        }
        if (!n[j] && !s[j]) return (TxKind)i;
    }
    return TX__COUNT;
}

/* ------------------------------------------------------------ persistencia --- */

Err book_tx_add(Db *db, const Tx *t)
{
    if (!t || t->kind >= TX__COUNT) return ERR_ARG;
    if (t->d == DATE_INVALID) return err_setf(ERR_ARG, "operacion sin fecha");

    /* Las operaciones sobre valores necesitan instrumento; los movimientos de
     * efectivo, no. Cruzarlo evita meter un depósito contra un ticker. */
    bool needs_instrument = (t->kind == TX_BUY || t->kind == TX_SELL ||
                             t->kind == TX_DIVIDEND || t->kind == TX_SPLIT);
    if (needs_instrument && t->instrument_id <= 0)
        return err_setf(ERR_ARG, "%s requiere un ticker conocido", tx_kind_name(t->kind));

    sqlite3_stmt *st = NULL;
    const char *sql =
        "INSERT INTO txn(instrument_id,d,kind,qty,price,fees,tax,ratio,currency,fx,note) "
        "VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11);";
    if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK)
        return err_setf(ERR_DB, "tx_add/prepare: %s", sqlite3_errmsg(db->h));

    if (t->instrument_id > 0) sqlite3_bind_int64(st, 1, t->instrument_id);
    else                      sqlite3_bind_null(st, 1);
    sqlite3_bind_int   (st, 2, t->d);
    sqlite3_bind_text  (st, 3, tx_kind_name(t->kind), -1, SQLITE_STATIC);
    sqlite3_bind_double(st, 4, t->qty);
    sqlite3_bind_int64 (st, 5, t->price);
    sqlite3_bind_int64 (st, 6, t->fees);
    sqlite3_bind_int64 (st, 7, t->tax);
    sqlite3_bind_double(st, 8, t->ratio);
    sqlite3_bind_text  (st, 9, t->currency[0] ? t->currency : "EUR", -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(st, 10, t->fx > 0 ? t->fx : 1.0);
    sqlite3_bind_text  (st, 11, t->note, -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? OK : err_setf(ERR_DB, "tx_add/step: %s", sqlite3_errmsg(db->h));
}

Err book_tx_delete(Db *db, int64_t id)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "DELETE FROM txn WHERE id=?1;", -1, &st, NULL) != SQLITE_OK)
        return err_setf(ERR_DB, "tx_delete/prepare: %s", sqlite3_errmsg(db->h));
    sqlite3_bind_int64(st, 1, id);
    int rc = sqlite3_step(st);
    int changed = sqlite3_changes(db->h);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return err_setf(ERR_DB, "tx_delete/step");
    return changed ? OK : err_setf(ERR_NOTFOUND, "no existe la operacion %lld", (long long)id);
}

static void tx_from_row(Tx *t, sqlite3_stmt *st)
{
    memset(t, 0, sizeof *t);
    t->id            = sqlite3_column_int64(st, 0);
    t->instrument_id = sqlite3_column_type(st, 1) == SQLITE_NULL ? 0
                                                                : sqlite3_column_int64(st, 1);
    t->d             = sqlite3_column_int(st, 2);
    t->kind          = tx_kind_parse((const char *)sqlite3_column_text(st, 3));
    t->qty           = sqlite3_column_double(st, 4);
    t->price         = sqlite3_column_int64(st, 5);
    t->fees          = sqlite3_column_int64(st, 6);
    t->tax           = sqlite3_column_int64(st, 7);
    t->ratio         = sqlite3_column_double(st, 8);
    snprintf(t->currency, sizeof t->currency, "%s",
             (const char *)sqlite3_column_text(st, 9) ? (const char *)sqlite3_column_text(st, 9) : "EUR");
    t->fx            = sqlite3_column_double(st, 10);
    const char *note = (const char *)sqlite3_column_text(st, 11);
    snprintf(t->note, sizeof t->note, "%s", note ? note : "");
    const char *tk   = (const char *)sqlite3_column_text(st, 12);
    snprintf(t->ticker, sizeof t->ticker, "%s", tk ? tk : "");
}

#define TX_COLS "t.id,t.instrument_id,t.d,t.kind,t.qty,t.price,t.fees,t.tax," \
                "t.ratio,t.currency,t.fx,t.note,i.ticker"

Err book_tx_each(Db *db, Date until, bool (*cb)(const Tx *, void *), void *ud)
{
    sqlite3_stmt *st = NULL;
    /* Orden estable: por fecha y luego por id. Dos operaciones del mismo día
     * tienen que reproducirse siempre igual o el FIFO no sería determinista. */
    const char *sql =
        "SELECT " TX_COLS " FROM txn t LEFT JOIN instrument i ON i.id=t.instrument_id "
        "WHERE t.d <= ?1 ORDER BY t.d, t.id;";
    if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK)
        return err_setf(ERR_DB, "tx_each/prepare: %s", sqlite3_errmsg(db->h));
    sqlite3_bind_int(st, 1, until > 0 ? until : 5000000);

    Tx t;
    while (sqlite3_step(st) == SQLITE_ROW) {
        tx_from_row(&t, st);
        if (!cb(&t, ud)) break;
    }
    sqlite3_finalize(st);
    return OK;
}

/* ----------------------------------------------------------- reconstruccion --- */

typedef struct {
    VEC(PosView) pos;
    Portfolio *pf;
    Err err;
} ReplayCtx;

static PosView *find_or_add(ReplayCtx *c, const Tx *t)
{
    for (size_t i = 0; i < c->pos.len; i++)
        if (c->pos.data[i].instrument_id == t->instrument_id) return &c->pos.data[i];

    PosView p;
    memset(&p, 0, sizeof p);
    p.instrument_id = t->instrument_id;
    snprintf(p.ticker, sizeof p.ticker, "%s", t->ticker);
    snprintf(p.currency, sizeof p.currency, "%s", t->currency);
    lots_init(&p.lots);
    if (!vec_push(&c->pos, p)) { c->err = ERR_MEM; return NULL; }
    return &c->pos.data[c->pos.len - 1];
}

/* Convierte a divisa base. Una compra en USD con el dólar a 1,08 no cuesta lo
 * mismo en euros que la misma compra con el dólar a 0,95: sin esto, la
 * plusvalía fiscal (que se calcula en euros) saldría mal. */
static Cents to_base(Cents amount, double fx)
{
    if (fx <= 0 || fx == 1.0) return amount;
    return (Cents)llround((double)amount * fx);
}

static bool replay(const Tx *t, void *ud)
{
    ReplayCtx *c = (ReplayCtx *)ud;
    Portfolio *pf = c->pf;
    pf->n_tx++;
    if (pf->first_tx == 0 || t->d < pf->first_tx) pf->first_tx = t->d;

    double fx = t->fx > 0 ? t->fx : 1.0;

    switch (t->kind) {
    case TX_DEPOSIT:
        pf->cash += t->price;            /* en depósitos, `price` es el importe */
        pf->contributed += t->price;
        break;
    case TX_WITHDRAW:
        pf->cash -= t->price;
        pf->contributed -= t->price;
        break;
    case TX_FEE:
        pf->cash -= to_base(t->fees, fx);
        pf->fees_total += to_base(t->fees, fx);
        break;

    case TX_BUY: {
        PosView *p = find_or_add(c, t);
        if (!p) return false;
        Err e = lots_buy(&p->lots, t->d, t->qty,
                         to_base(t->price, fx), to_base(t->fees, fx));
        if (e != OK) { c->err = e; return false; }
        Cents spent = (Cents)llround(t->qty * (double)to_base(t->price, fx))
                    + to_base(t->fees, fx);
        pf->cash -= spent;
        p->fees_paid += to_base(t->fees, fx);
        pf->fees_total += to_base(t->fees, fx);
        break;
    }
    case TX_SELL: {
        PosView *p = find_or_add(c, t);
        if (!p) return false;
        SaleResult sr;
        Err e = lots_sell(&p->lots, t->d, t->qty,
                          to_base(t->price, fx), to_base(t->fees, fx), &sr);
        if (e != OK) {
            /* Una venta sin posición suficiente es un error de datos, no algo
             * que haya que "arreglar" en silencio inventando un lote. */
            LOG_W("%s %s: %s", t->ticker, tx_kind_name(t->kind), err_msg());
            c->err = e;
            return false;
        }
        pf->cash += sr.proceeds;
        p->realized_gain += sr.gain;
        pf->realized_total += sr.gain;
        p->fees_paid += to_base(t->fees, fx);
        pf->fees_total += to_base(t->fees, fx);
        break;
    }
    case TX_DIVIDEND: {
        PosView *p = find_or_add(c, t);
        if (!p) return false;
        /* `price` es el importe bruto total; `tax` la retención en origen. */
        Cents net = to_base(t->price - t->tax, fx);
        pf->cash += net;
        p->dividends += net;
        pf->dividends_total += net;
        break;
    }
    case TX_SPLIT: {
        PosView *p = find_or_add(c, t);
        if (!p) return false;
        Err e = lots_split(&p->lots, t->ratio > 0 ? t->ratio : 1.0);
        if (e != OK) { c->err = e; return false; }
        break;
    }
    default:
        LOG_W("operacion de tipo desconocido en la fecha %d", t->d);
        break;
    }
    return true;
}

Err book_build(Arena *a, Db *db, Date as_of, Portfolio *out)
{
    memset(out, 0, sizeof *out);
    out->as_of = as_of ? as_of : date_today();

    ReplayCtx c;
    memset(&c, 0, sizeof c);
    vec_init(&c.pos);
    c.pf = out;

    Err e = book_tx_each(db, out->as_of, replay, &c);
    if (e == OK) e = c.err;
    if (e != OK) { vec_free(&c.pos); return e; }

    /* Valoración: precio más reciente conocido a `as_of`. Mismo criterio
     * point-in-time que en el resto del sistema. */
    size_t kept = 0;
    for (size_t i = 0; i < c.pos.len; i++) {
        PosView *p = &c.pos.data[i];
        if (lots_qty(&p->lots) <= 1e-9) {
            /* Posición cerrada: su plusvalía realizada ya está en el total. */
            continue;
        }
        Instrument in;
        if (db_instrument_get(db, p->instrument_id, &in) == OK) {
            snprintf(p->name, sizeof p->name, "%s", in.name);
            snprintf(p->sector, sizeof p->sector, "%s", in.sector);
            if (in.currency[0]) snprintf(p->currency, sizeof p->currency, "%s", in.currency);
        }

        Bar *bars = NULL;
        size_t nb = 0;
        size_t mark = arena_mark(a);
        if (db_price_load(db, a, p->instrument_id, 0, out->as_of, &bars, &nb) == OK && nb) {
            p->price = (Cents)llround(bars[nb - 1].close * 100.0);
            p->price_date = bars[nb - 1].d;
        }
        arena_release(a, mark);

        p->market_value = (Cents)llround(lots_qty(&p->lots) * (double)p->price);
        p->unrealized   = p->market_value - lots_cost_basis(&p->lots);

        c.pos.data[kept++] = *p;
    }
    c.pos.len = kept;

    for (size_t i = 0; i < c.pos.len; i++) {
        out->market_value += c.pos.data[i].market_value;
        out->cost_basis   += lots_cost_basis(&c.pos.data[i].lots);
        out->unrealized   += c.pos.data[i].unrealized;
    }
    out->total_value = out->market_value + out->cash;

    for (size_t i = 0; i < c.pos.len; i++)
        c.pos.data[i].weight = out->market_value > 0
            ? (double)c.pos.data[i].market_value / (double)out->market_value : 0.0;

    if (c.pos.len) {
        PosView *dst = ARENA_ARR(a, PosView, c.pos.len);
        if (!dst) { vec_free(&c.pos); return ERR_MEM; }
        memcpy(dst, c.pos.data, c.pos.len * sizeof(PosView));
        out->pos = dst;
        out->n = c.pos.len;
    }
    vec_free(&c.pos);
    return OK;
}

/* ------------------------------------------------------------------ fiscal --- */

typedef struct {
    int year;
    TaxYear *ty;
    VEC(PosView) pos;
    Err err;
} TaxCtx;

static bool tax_replay(const Tx *t, void *ud)
{
    TaxCtx *c = (TaxCtx *)ud;
    double fx = t->fx > 0 ? t->fx : 1.0;
    int y = date_year(t->d);

    PosView *p = NULL;
    if (t->instrument_id > 0) {
        for (size_t i = 0; i < c->pos.len; i++)
            if (c->pos.data[i].instrument_id == t->instrument_id) { p = &c->pos.data[i]; break; }
        if (!p) {
            PosView np;
            memset(&np, 0, sizeof np);
            np.instrument_id = t->instrument_id;
            snprintf(np.ticker, sizeof np.ticker, "%s", t->ticker);
            lots_init(&np.lots);
            if (!vec_push(&c->pos, np)) { c->err = ERR_MEM; return false; }
            p = &c->pos.data[c->pos.len - 1];
        }
    }

    switch (t->kind) {
    case TX_BUY:
        lots_buy(&p->lots, t->d, t->qty, to_base(t->price, fx), to_base(t->fees, fx));
        break;
    case TX_SPLIT:
        lots_split(&p->lots, t->ratio > 0 ? t->ratio : 1.0);
        break;
    case TX_SELL: {
        SaleResult sr;
        if (lots_sell(&p->lots, t->d, t->qty, to_base(t->price, fx),
                      to_base(t->fees, fx), &sr) != OK) return true;
        if (y == c->year) {
            c->ty->n_sales++;
            if (sr.gain >= 0) c->ty->gains += sr.gain;
            else              c->ty->losses += -sr.gain;
            c->ty->net += sr.gain;
        }
        break;
    }
    case TX_DIVIDEND:
        if (y == c->year) {
            c->ty->dividends_gross += to_base(t->price, fx);
            c->ty->withheld        += to_base(t->tax, fx);
        }
        break;
    default:
        break;
    }
    return true;
}

Err book_tax_year(Arena *a, Db *db, int year, TaxYear *out)
{
    (void)a;
    memset(out, 0, sizeof *out);
    out->year = year;

    TaxCtx c;
    memset(&c, 0, sizeof c);
    c.year = year;
    c.ty = out;
    vec_init(&c.pos);

    /* Hay que reproducir DESDE EL PRINCIPIO, no sólo el año pedido: el coste
     * FIFO de una venta de 2026 puede venir de una compra de 2015. */
    Err e = book_tx_each(db, date_from_ymd(year, 12, 31), tax_replay, &c);
    if (e == OK) e = c.err;
    vec_free(&c.pos);
    return e;
}
