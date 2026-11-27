/* costs.h — modelo de costes de ejecución.
 *
 * Un backtest sin costes es ficción. Y no basta con la comisión: para un
 * inversor español que compra en dólares, el cambio de divisa suele costar más
 * que la comisión, y el impuesto sobre la plusvalía más que las dos juntas.
 *
 * Regla de sanidad que el informe aplica al final: si la estrategia deja de
 * ser atractiva al subir los costes un 50%, es que vivía de los costes y no
 * del modelo. */
#ifndef INVEST_COSTS_H
#define INVEST_COSTS_H

#include "../portfolio/lots.h"

typedef struct {
    Cents  commission_fixed;   /* mínimo por operación */
    double commission_pct;
    double spread_pct;         /* medio spread pagado al cruzar */
    double slippage_pct;       /* impacto propio; despreciable para particular */
    double fx_spread;          /* por conversión de divisa */
    double itf_pct;            /* tasa sobre transacciones en la compra */
    bool   apply_taxes;        /* simular el IRPF de las plusvalías */
    double stress_multiplier;  /* 1.0 normal; 1.5 para el test de robustez */
} CostModel;

void costs_default(CostModel *c);

/* Coste total de una compra (sin contar el importe). */
Cents costs_buy(const CostModel *c, Cents value);
/* Coste total de una venta, impuestos aparte. */
Cents costs_sell(const CostModel *c, Cents value);

#endif
