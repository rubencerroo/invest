#include "costs.h"
#include <math.h>
#include <string.h>

void costs_default(CostModel *c)
{
    memset(c, 0, sizeof *c);
    c->commission_fixed  = 100;      /* 1,00 EUR mínimo */
    c->commission_pct    = 0.0005;   /* 0,05% */
    c->spread_pct        = 0.0002;   /* blue chips; en small caps es 10x más */
    c->slippage_pct      = 0.0;      /* un particular no mueve el precio */
    c->fx_spread         = 0.0025;   /* 0,25% por conversión: el coste olvidado */
    c->itf_pct           = 0.0;      /* el universo es US; en ES sería 0,002 */
    c->apply_taxes       = true;
    c->stress_multiplier = 1.0;
}

static Cents commission(const CostModel *c, Cents value)
{
    Cents pct = (Cents)llround((double)value * c->commission_pct);
    return pct > c->commission_fixed ? pct : c->commission_fixed;
}

Cents costs_buy(const CostModel *c, Cents value)
{
    if (value <= 0) return 0;
    double variable = c->spread_pct + c->slippage_pct + c->fx_spread + c->itf_pct;
    Cents total = commission(c, value) + (Cents)llround((double)value * variable);
    return (Cents)llround((double)total * c->stress_multiplier);
}

Cents costs_sell(const CostModel *c, Cents value)
{
    if (value <= 0) return 0;
    /* En la venta no hay ITF: se paga en la compra. */
    double variable = c->spread_pct + c->slippage_pct + c->fx_spread;
    Cents total = commission(c, value) + (Cents)llround((double)value * variable);
    return (Cents)llround((double)total * c->stress_multiplier);
}
