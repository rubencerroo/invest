/* rules.h — de pesos objetivo a órdenes concretas.
 *
 * Aquí es donde el sistema deja de ser un modelo y empieza a ser útil, y donde
 * están las dos ideas que más dinero ahorran:
 *
 * 1. BANDAS E HISTÉRESIS. Una acción no se vende porque haya caído del percentil
 *    70 al 69. Se vende cuando cae por debajo del 50. Reduce muchísimo la
 *    rotación con una pérdida mínima de calidad de señal.
 *
 * 2. PRIORIDAD AL FLUJO NUEVO. Dirigir el dinero que entra hacia las posiciones
 *    infraponderadas consigue el 70-80% del efecto de un rebalanceo completo
 *    con CERO coste fiscal. Es la técnica más infravalorada que existe y el
 *    motor la aplica antes de plantearse ninguna venta. */
#ifndef INVEST_RULES_H
#define INVEST_RULES_H

#include "../model/factor.h"
#include "../portfolio/book.h"
#include "../portfolio/tax_es.h"

typedef enum {
    ACT_HOLD = 0, ACT_BUY, ACT_ADD, ACT_TRIM, ACT_SELL, ACT__COUNT
} Action;

const char *action_name(Action a);

typedef struct {
    /* Bandas de rebalanceo: hay que superar LAS DOS. Una sola deja pasar
     * ajustes ridículos en posiciones pequeñas o en posiciones grandes. */
    double band_absolute;      /* p.p. de desviación (0.02 = 2 puntos) */
    double band_relative;      /* fracción del peso objetivo (0.25 = 25%) */
    double min_order_vs_cost;  /* la orden debe valer N veces la comisión */

    /* Histéresis del score: se entra alto y se sale bajo. */
    double enter_percentile;
    double exit_percentile;

    /* Costes del broker, para decidir si un ajuste compensa. */
    Cents  commission_fixed;
    double commission_pct;
    double fx_spread;

    double max_weight;
    int    max_positions;
    bool   allow_sells;        /* false = sólo comprar con el dinero nuevo */
} RebalanceRules;

void rules_default(RebalanceRules *r);

typedef struct {
    char    ticker[24];
    int64_t instrument_id;
    Action  action;
    double  w_current, w_target, drift;
    double  qty;
    Cents   price;
    Cents   value;            /* importe de la orden */
    Cents   commission;
    Cents   tax_cost;         /* cuota que se realizaría al vender */
    Cents   net_benefit;      /* mejora esperada menos costes */
    double  score;
    bool    wash_sale_risk;
    char    reason[160];
} Order;

typedef struct {
    Order  *order;
    size_t  n;
    Cents   cash_available;
    Cents   cash_used;
    Cents   total_commissions;
    Cents   total_tax;
    double  turnover;          /* fracción de la cartera que se mueve */
    size_t  n_buys, n_sells;
    bool    sells_suppressed;  /* hubo ventas descartadas por coste fiscal */
    size_t  n_suppressed;
} RebalancePlan;

/* Genera el plan. `targets` son pesos objetivo por ticker del universo
 * candidato; `scores` permite explicar y aplicar la histéresis. */
Err rules_build_plan(Arena *a, Db *db, const Portfolio *pf,
                     const Candidate *cand, const FactorScore *fs, size_t n_cand,
                     const double *targets, Cents new_cash,
                     const RebalanceRules *r, const TaxScale *scale,
                     RebalancePlan *out);

#endif
