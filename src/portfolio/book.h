/* book.h — cartera real: operaciones, posiciones y resultado.
 *
 * Diseño: la ÚNICA fuente de verdad son las operaciones. Las posiciones no se
 * guardan, se reconstruyen reproduciendo las operaciones en orden. Así nunca
 * puede haber una posición que no cuadre con su historial, y se puede
 * responder "¿cómo estaba la cartera el 3 de marzo?" sin guardar fotos.
 *
 * Todo el dinero en céntimos (enteros de 64 bits). */
#ifndef INVEST_BOOK_H
#define INVEST_BOOK_H

#include "../data/db.h"
#include "lots.h"

typedef enum {
    TX_BUY = 0, TX_SELL, TX_DIVIDEND, TX_FEE, TX_SPLIT,
    TX_DEPOSIT, TX_WITHDRAW, TX__COUNT
} TxKind;

const char *tx_kind_name(TxKind k);
TxKind      tx_kind_parse(const char *s);

typedef struct {
    int64_t id;
    int64_t instrument_id;   /* 0 en depósitos y retiradas */
    char    ticker[24];
    Date    d;
    TxKind  kind;
    double  qty;
    Cents   price;           /* por acción */
    Cents   fees;
    Cents   tax;             /* retención en origen de los dividendos */
    double  ratio;           /* sólo en TX_SPLIT */
    char    currency[8];
    double  fx;              /* a divisa base; 1.0 si ya está en base */
    char    note[128];
} Tx;

Err book_tx_add(Db *db, const Tx *t);
Err book_tx_delete(Db *db, int64_t id);
Err book_tx_each(Db *db, Date until, bool (*cb)(const Tx *, void *), void *ud);

/* Una posición reconstruida a fecha `as_of`. */
typedef struct {
    int64_t   instrument_id;
    char      ticker[24];
    char      name[128];
    char      sector[64];
    char      currency[8];
    LotBook   lots;
    Cents     realized_gain;        /* acumulado histórico de esta posición */
    Cents     dividends;            /* netos de retención */
    Cents     fees_paid;
    /* Valoración a `as_of` */
    Cents     price;
    Date      price_date;
    Cents     market_value;
    Cents     unrealized;
    double    weight;               /* sobre el valor total de la cartera */
} PosView;

typedef struct {
    PosView *pos;
    size_t   n;
    Cents    cash;
    Cents    market_value;      /* sólo posiciones */
    Cents    total_value;       /* posiciones + efectivo */
    Cents    cost_basis;
    Cents    unrealized;
    Cents    realized_total;
    Cents    dividends_total;
    Cents    fees_total;
    Cents    contributed;       /* depósitos - retiradas */
    Date     as_of;
    Date     first_tx;
    size_t   n_tx;
} Portfolio;

/* Reproduce todas las operaciones hasta `as_of` (0 = hoy) y valora. */
Err book_build(Arena *a, Db *db, Date as_of, Portfolio *out);

/* Plusvalías realizadas de un ejercicio fiscal, para el informe de renta. */
typedef struct {
    int    year;
    Cents  gains, losses, net;
    Cents  dividends_gross, withheld;
    int    n_sales;
} TaxYear;

Err book_tax_year(Arena *a, Db *db, int year, TaxYear *out);

#endif
