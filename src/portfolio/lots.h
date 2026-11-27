/* lots.h — contabilidad por lotes con criterio FIFO.
 *
 * Por qué FIFO y no coste medio: en España, al vender valores homogéneos se
 * consideran vendidos LOS ADQUIRIDOS PRIMERO. No se puede elegir el lote (a
 * diferencia de EE. UU.). Eso tiene una consecuencia práctica dura: si has
 * acumulado una posición durante años, vender una parte realiza la plusvalía
 * más antigua, que suele ser la mayor. El sistema tiene que saber la plusvalía
 * EXACTA de cualquier venta parcial ANTES de proponerla.
 *
 * El dinero se lleva en enteros de 64 bits (céntimos). Mezclar double y dinero
 * es la causa clásica de descuadres de un céntimo que luego rompen la
 * conciliación fiscal. Los double se reservan para el cálculo estadístico. */
#ifndef INVEST_LOTS_H
#define INVEST_LOTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../core/date.h"
#include "../core/err.h"
#include "../core/mem.h"

typedef int64_t Cents;

#define LOTS_MAX 256          /* lotes abiertos por posición */

typedef struct {
    Date   d;                 /* fecha de adquisición */
    double qty;               /* acciones que quedan vivas en este lote */
    double qty_original;
    Cents  cost_per_share;    /* coste unitario, comisiones incluidas */
    Cents  fees;              /* comisiones de la compra, proporcionales */
} Lot;

typedef struct {
    Lot    lot[LOTS_MAX];
    size_t n;
    double qty;               /* total de acciones */
    Cents  cost_basis;        /* coste total vivo */
} LotBook;

void  lots_init(LotBook *b);
double lots_qty(const LotBook *b);
Cents lots_cost_basis(const LotBook *b);
/* Coste medio por acción. Informativo: en España NO determina la plusvalía. */
Cents lots_avg_cost(const LotBook *b);

Err lots_buy(LotBook *b, Date d, double qty, Cents price_per_share, Cents fees);

/* Detalle de una venta, lote a lote. */
typedef struct {
    double qty_sold;
    Cents  proceeds;          /* neto de comisiones de venta */
    Cents  cost_basis;        /* coste FIFO de lo vendido */
    Cents  gain;              /* proceeds - cost_basis */
    int    lots_touched;
    int    days_held_min, days_held_max;
    bool   partial;           /* quedan acciones vivas después */
} SaleResult;

/* Vende `qty` aplicando FIFO. Falla con ERR_DATA si no hay suficientes. */
Err lots_sell(LotBook *b, Date d, double qty, Cents price_per_share, Cents fees,
              SaleResult *out);

/* Plusvalía latente a un precio dado, sin ejecutar nada: es lo que el
 * optimizador necesita para decidir si una venta compensa. */
Cents lots_unrealized(const LotBook *b, Cents price_per_share);
/* Plusvalía que se REALIZARÍA al vender `qty` a ese precio, sin tocar el libro. */
Cents lots_gain_if_sold(const LotBook *b, double qty, Cents price_per_share, Cents fees);

/* Ajuste por split: multiplica las acciones y divide el coste unitario.
 * El coste total del lote no cambia, que es justo lo correcto. */
Err lots_split(LotBook *b, double ratio);

#endif
