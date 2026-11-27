#include "lots.h"

#include <math.h>
#include <string.h>

/* Tolerancia para comparar cantidades de acciones: los fraccionarios de
 * algunos brokers y los splits dejan colas de decimales. */
#define QTY_EPS 1e-9

void lots_init(LotBook *b) { memset(b, 0, sizeof *b); }

double lots_qty(const LotBook *b) { return b->qty; }
Cents  lots_cost_basis(const LotBook *b) { return b->cost_basis; }

Cents lots_avg_cost(const LotBook *b)
{
    if (b->qty <= QTY_EPS) return 0;
    return (Cents)llround((double)b->cost_basis / b->qty);
}

static void recompute_totals(LotBook *b)
{
    double q = 0;
    double cost = 0;
    for (size_t i = 0; i < b->n; i++) {
        q += b->lot[i].qty;
        cost += b->lot[i].qty * (double)b->lot[i].cost_per_share;
    }
    b->qty = q;
    b->cost_basis = (Cents)llround(cost);
}

Err lots_buy(LotBook *b, Date d, double qty, Cents price_per_share, Cents fees)
{
    if (!b || qty <= 0) return ERR_ARG;
    if (b->n >= LOTS_MAX)
        return err_setf(ERR_DATA, "demasiados lotes abiertos (max %d)", LOTS_MAX);

    /* Las comisiones de compra forman parte del coste de adquisición: suben
     * la base y por tanto reducen la plusvalía futura. */
    double cost_unit = (double)price_per_share + (double)fees / qty;

    Lot *l = &b->lot[b->n++];
    l->d = d;
    l->qty = qty;
    l->qty_original = qty;
    l->cost_per_share = (Cents)llround(cost_unit);
    l->fees = fees;

    recompute_totals(b);
    return OK;
}

Err lots_sell(LotBook *b, Date d, double qty, Cents price_per_share, Cents fees,
              SaleResult *out)
{
    if (!b || !out || qty <= 0) return ERR_ARG;
    memset(out, 0, sizeof *out);

    if (qty > b->qty + QTY_EPS)
        return err_setf(ERR_DATA, "venta de %.4f acciones con solo %.4f en cartera",
                        qty, b->qty);

    double remaining = qty;
    double cost = 0;
    int touched = 0;
    int dmin = 0, dmax = 0;
    bool first = true;

    /* FIFO: se consumen los lotes en orden de adquisición. El array ya está
     * en ese orden porque las compras se añaden al final. */
    size_t i = 0;
    while (remaining > QTY_EPS && i < b->n) {
        Lot *l = &b->lot[i];
        if (l->qty <= QTY_EPS) { i++; continue; }

        double take = (l->qty <= remaining) ? l->qty : remaining;
        cost += take * (double)l->cost_per_share;
        l->qty -= take;
        remaining -= take;
        touched++;

        int held = date_diff_days(d, l->d);
        if (first) { dmin = dmax = held; first = false; }
        else { if (held < dmin) dmin = held; if (held > dmax) dmax = held; }

        if (l->qty <= QTY_EPS) i++;
    }

    /* Compactar: eliminar los lotes agotados conservando el orden. */
    size_t w = 0;
    for (size_t r = 0; r < b->n; r++)
        if (b->lot[r].qty > QTY_EPS) b->lot[w++] = b->lot[r];
    b->n = w;
    recompute_totals(b);

    out->qty_sold    = qty;
    out->proceeds    = (Cents)llround(qty * (double)price_per_share) - fees;
    out->cost_basis  = (Cents)llround(cost);
    out->gain        = out->proceeds - out->cost_basis;
    out->lots_touched = touched;
    out->days_held_min = dmin;
    out->days_held_max = dmax;
    out->partial     = b->qty > QTY_EPS;
    return OK;
}

Cents lots_unrealized(const LotBook *b, Cents price_per_share)
{
    if (!b || b->qty <= QTY_EPS) return 0;
    double mv = b->qty * (double)price_per_share;
    return (Cents)llround(mv) - b->cost_basis;
}

Cents lots_gain_if_sold(const LotBook *b, double qty, Cents price_per_share, Cents fees)
{
    if (!b || qty <= 0 || qty > b->qty + QTY_EPS) return 0;

    /* Simulación sobre una copia: esta función se llama desde el motor de
     * decisión y NO puede tener efectos secundarios. */
    double remaining = qty;
    double cost = 0;
    for (size_t i = 0; i < b->n && remaining > QTY_EPS; i++) {
        double take = (b->lot[i].qty <= remaining) ? b->lot[i].qty : remaining;
        cost += take * (double)b->lot[i].cost_per_share;
        remaining -= take;
    }
    Cents proceeds = (Cents)llround(qty * (double)price_per_share) - fees;
    return proceeds - (Cents)llround(cost);
}

Err lots_split(LotBook *b, double ratio)
{
    if (!b || ratio <= 0) return ERR_ARG;
    for (size_t i = 0; i < b->n; i++) {
        b->lot[i].qty *= ratio;
        b->lot[i].qty_original *= ratio;
        /* El coste TOTAL del lote no cambia con un split: sólo se reparte
         * entre más acciones. Tocar el coste total aquí sería inventar una
         * plusvalía o una minusvalía de la nada. */
        b->lot[i].cost_per_share = (Cents)llround((double)b->lot[i].cost_per_share / ratio);
    }
    recompute_totals(b);
    return OK;
}
