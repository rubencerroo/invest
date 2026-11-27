/* tax_es.h — fiscalidad española aplicada a la decisión de invertir.
 *
 * Esto NO es un módulo de "hacer la declaración". Es parte del optimizador.
 * Con un marginal del 21%, una estrategia que rote el 100% anual necesita
 * batir a un buy-and-hold por más de dos puntos sólo para empatar. Si el coste
 * fiscal no entra en la función objetivo, el sistema propone rotaciones que
 * destruyen valor y nadie se entera.
 *
 * Aviso: esto no es asesoramiento fiscal. Modela las reglas generales; tu caso
 * concreto (forales, mínimos, compensaciones de años anteriores) lo tiene que
 * revisar un asesor. */
#ifndef INVEST_TAX_ES_H
#define INVEST_TAX_ES_H

#include <stdbool.h>
#include "../data/db.h"
#include "lots.h"

/* Escala estatal de la base del ahorro (2026). Sin componente autonómico.
 * País Vasco y Navarra tienen normativa foral propia: parametrizable. */
typedef struct {
    Cents  bracket[8];   /* límites superiores en céntimos */
    double rate[8];
    int    n;
} TaxScale;

void tax_es_default_scale(TaxScale *s);

/* Tipo MARGINAL aplicable al siguiente euro de ganancia, dado lo que ya
 * llevas acumulado en la base del ahorro este año. Es el que importa para
 * decidir, no el tipo medio. */
double tax_marginal_rate(const TaxScale *s, Cents savings_base_so_far);

/* Cuota que costaría realizar `gain`, teniendo en cuenta las pérdidas
 * pendientes de compensar y lo ya acumulado este ejercicio. */
Cents tax_on_gain(const TaxScale *s, Cents gain, Cents losses_available,
                  Cents savings_base_so_far);

/* --- Regla de los dos meses ---------------------------------------------- */

/* Una PÉRDIDA no computa si se recompran valores homogéneos dentro de los dos
 * meses anteriores o posteriores a la venta. La pérdida no se pierde: queda
 * diferida. Consecuencia práctica: un rebalanceo que venda y recompre el mismo
 * valor puede anular la pérdida fiscal con la que contabas.
 *
 * Devuelve true si comprar HOY bloquearía una pérdida vendida recientemente,
 * o si vender hoy con pérdida quedaría bloqueado por una compra reciente. */
bool tax_wash_sale_blocked(Db *db, int64_t instrument_id, Date d);
#define TAX_WASH_WINDOW_DAYS 60

/* --- Impuesto sobre transacciones financieras ---------------------------- */

/* Se paga en la COMPRA, no en la venta, y se aplica aunque operes desde un
 * broker extranjero. España 0,2% (cotizadas > 1.000 M€), Francia 0,3%,
 * Italia 0,1%. Si no se modela, las acciones españolas parecen más baratas
 * de comprar de lo que son. */
Cents tax_itf_on_buy(const char *country, Cents value, double market_cap_eur);

/* --- Dividendos ---------------------------------------------------------- */

/* Retención en origen por país. El exceso sobre el tipo del convenio sólo se
 * recupera reclamándolo al fisco extranjero, lo que para importes pequeños no
 * compensa: en la práctica se pierde. Por eso el score de dividendo debe usar
 * el rendimiento NETO, no el bruto. */
double tax_withholding_rate(const char *country, bool treaty_form);
double tax_net_dividend_yield(double gross_yield, const char *country, bool treaty_form);

/* --- Coste total de una venta -------------------------------------------- */

typedef struct {
    Cents gross_proceeds;
    Cents commission;
    Cents fx_cost;
    Cents realized_gain;
    Cents tax_due;
    Cents net_proceeds;       /* lo que queda de verdad */
    double effective_drag;    /* coste total / valor vendido */
    bool   wash_sale_risk;
} SaleCost;

/* Coste real de vender `qty` de una posición, con todo incluido. Es la función
 * que impide que el sistema proponga una rotación que no compensa. */
void tax_sale_cost(const TaxScale *s, const LotBook *lots, double qty,
                   Cents price, Cents commission, double fx_spread,
                   Cents losses_available, Cents savings_base_so_far,
                   bool wash_risk, SaleCost *out);

#endif
