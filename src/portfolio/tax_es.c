#include "tax_es.h"
#include "../core/log.h"

#include <math.h>
#include <sqlite3.h>
#include <string.h>

void tax_es_default_scale(TaxScale *s)
{
    memset(s, 0, sizeof *s);
    /* Base del ahorro, escala estatal 2026. En céntimos. */
    s->bracket[0] =    600000LL; s->rate[0] = 0.19;   /*      0 -   6.000 */
    s->bracket[1] =   5000000LL; s->rate[1] = 0.21;   /*  6.000 -  50.000 */
    s->bracket[2] =  20000000LL; s->rate[2] = 0.23;   /* 50.000 - 200.000 */
    s->bracket[3] =  30000000LL; s->rate[3] = 0.27;   /*200.000 - 300.000 */
    s->bracket[4] = (Cents)1e15; s->rate[4] = 0.30;   /* más de 300.000   */
    s->n = 5;
}

double tax_marginal_rate(const TaxScale *s, Cents base)
{
    if (base < 0) base = 0;
    for (int i = 0; i < s->n; i++)
        if (base < s->bracket[i]) return s->rate[i];
    return s->rate[s->n - 1];
}

Cents tax_on_gain(const TaxScale *s, Cents gain, Cents losses_available, Cents base)
{
    if (gain <= 0) return 0;

    /* Las pérdidas pendientes compensan euro a euro antes de tributar: vender
     * con ganancia cuando arrastras pérdidas puede costar exactamente cero. */
    Cents taxable = gain - (losses_available > 0 ? losses_available : 0);
    if (taxable <= 0) return 0;

    /* Se recorre la escala por tramos: el tipo no es único, y usar el marginal
     * sobre todo el importe exageraría la factura. */
    Cents tax = 0;
    Cents lo = base;
    Cents hi = base + taxable;
    for (int i = 0; i < s->n && lo < hi; i++) {
        Cents top = s->bracket[i];
        if (top <= lo) continue;
        Cents chunk = (hi < top ? hi : top) - lo;
        tax += (Cents)llround((double)chunk * s->rate[i]);
        lo += chunk;
    }
    return tax;
}

/* ------------------------------------------------------------ dos meses --- */

bool tax_wash_sale_blocked(Db *db, int64_t instrument_id, Date d)
{
    if (!db || instrument_id <= 0) return false;

    /* Basta con saber si hay CUALQUIER operación de compra o venta del mismo
     * valor dentro de la ventana: es la condición que activa la regla. */
    sqlite3_stmt *st = NULL;
    const char *sql =
        "SELECT COUNT(*) FROM txn WHERE instrument_id=?1 AND kind IN ('BUY','SELL') "
        "AND d >= ?2 AND d <= ?3;";
    if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, instrument_id);
    sqlite3_bind_int  (st, 2, d - TAX_WASH_WINDOW_DAYS);
    sqlite3_bind_int  (st, 3, d + TAX_WASH_WINDOW_DAYS);

    int n = 0;
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n > 0;
}

/* ----------------------------------------------------------------- ITF --- */

Cents tax_itf_on_buy(const char *country, Cents value, double market_cap_eur)
{
    if (!country || value <= 0) return 0;
    double rate = 0.0;

    if (strcmp(country, "ES") == 0) {
        /* Sólo cotizadas españolas con capitalización > 1.000 M€. */
        if (market_cap_eur <= 0 || market_cap_eur >= 1e9) rate = 0.002;
    } else if (strcmp(country, "FR") == 0) {
        if (market_cap_eur <= 0 || market_cap_eur >= 1e9) rate = 0.003;
    } else if (strcmp(country, "IT") == 0) {
        rate = 0.001;
    }
    return (Cents)llround((double)value * rate);
}

/* --------------------------------------------------------- dividendos --- */

typedef struct { const char *cc; double standard, treaty; } Withholding;

/* El tipo del convenio sólo aplica si has presentado el formulario (W-8BEN en
 * EE. UU.). Sin él, EE. UU. retiene el 30% en vez del 15%: quince puntos de
 * diferencia que se pierden sin más. */
static const Withholding k_wh[] = {
    { "US", 0.30, 0.15 },
    { "FR", 0.28, 0.15 },
    { "DE", 0.26375, 0.15 },
    { "CH", 0.35, 0.15 },
    { "GB", 0.00, 0.00 },
    { "NL", 0.15, 0.15 },
    { "ES", 0.19, 0.19 },
    { "IT", 0.26, 0.15 },
    { "CA", 0.25, 0.15 },
    { "JP", 0.2042, 0.10 },
};

double tax_withholding_rate(const char *country, bool treaty_form)
{
    if (!country) return 0.0;
    for (size_t i = 0; i < sizeof k_wh / sizeof *k_wh; i++)
        if (strcmp(k_wh[i].cc, country) == 0)
            return treaty_form ? k_wh[i].treaty : k_wh[i].standard;
    return 0.15;   /* supuesto prudente para lo no catalogado */
}

double tax_net_dividend_yield(double gross_yield, const char *country, bool treaty_form)
{
    if (gross_yield != gross_yield) return gross_yield;   /* NaN se propaga */
    return gross_yield * (1.0 - tax_withholding_rate(country, treaty_form));
}

/* ------------------------------------------------------- coste de venta --- */

void tax_sale_cost(const TaxScale *s, const LotBook *lots, double qty,
                   Cents price, Cents commission, double fx_spread,
                   Cents losses_available, Cents savings_base_so_far,
                   bool wash_risk, SaleCost *out)
{
    memset(out, 0, sizeof *out);
    if (!lots || qty <= 0 || price <= 0) return;

    out->gross_proceeds = (Cents)llround(qty * (double)price);
    out->commission = commission;
    /* El cambio de divisa se olvida siempre y suele ser más caro que la
     * comisión: 0,25-0,50% por conversión en muchos brokers. */
    out->fx_cost = (Cents)llround((double)out->gross_proceeds * fx_spread);

    out->realized_gain = lots_gain_if_sold(lots, qty, price, commission + out->fx_cost);
    out->tax_due = tax_on_gain(s, out->realized_gain, losses_available, savings_base_so_far);

    out->net_proceeds = out->gross_proceeds - out->commission - out->fx_cost - out->tax_due;
    out->effective_drag = out->gross_proceeds > 0
        ? (double)(out->commission + out->fx_cost + out->tax_due) / (double)out->gross_proceeds
        : 0.0;
    out->wash_sale_risk = wash_risk && out->realized_gain < 0;
}
