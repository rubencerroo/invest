/* core.h — el núcleo indexado de la cartera.
 *
 * Por qué existe este módulo separado del selector de acciones:
 *
 * Un ETF no tiene ROIC, ni margen operativo, ni Piotroski. Meterlo en el mismo
 * ranking de percentiles que una empresa no produce un resultado malo: produce
 * un resultado SIN SIGNIFICADO, porque los percentiles se calculan sobre una
 * distribución que el fondo no habita. Así que se evalúan aparte y con los
 * criterios que sí aplican a un fondo:
 *
 *   - El COSTE, que es el único dato futuro que se conoce con certeza. Nadie
 *     sabe lo que rendirá un fondo; todo el mundo sabe lo que cobra. A treinta
 *     años, la diferencia entre 0,03% y 0,95% anual se lleva cerca de un cuarto
 *     del capital final. Es la única palanca que funciona siempre.
 *   - La AMPLITUD: cuántas empresas hay dentro y qué parte del mercado cubren.
 *   - El COMPORTAMIENTO pasado: rentabilidad, volatilidad y peor caída, que no
 *     predicen nada pero dicen qué habrías tenido que aguantar.
 *
 * Y el motivo de fondo: el backtest de este sistema NO bate al índice. Mientras
 * eso siga siendo cierto, el núcleo indexado no es una opción más de la
 * aplicación: es la referencia contra la que todo lo demás tiene que
 * justificarse. */
#ifndef INVEST_CORE_H
#define INVEST_CORE_H

#include "../data/db.h"
#include "../core/mem.h"
#include "../portfolio/book.h"

#define CORE_MAX_REASONS 5

typedef struct {
    char   ticker[24];
    char   name[128];
    char   role[16];            /* nucleo | global | factor | bonos | sector... */
    char   domicile[8];         /* IE, LU, US... US no se puede comprar desde la UE */
    char   coverage[16];        /* mundo | desarrollados | eeuu | emergentes */
    double expense_ratio;       /* tanto por uno; NA si no se sabe */

    double cagr;                /* rentabilidad anualizada de su historia */
    double volatility;
    double max_dd;
    int    years;               /* anios de historia disponibles */
    Cents  price;

    bool   in_portfolio;
    double weight_now, weight_target;
    Cents  amount;
    double qty;

    bool   recommended;         /* el elegido dentro de su papel */
    char   headline[220];
    char   pros[CORE_MAX_REASONS][220];  int n_pros;
    char   cons[CORE_MAX_REASONS][220];  int n_cons;
} CoreFund;

typedef struct {
    CoreFund *fund;
    size_t    n;
    size_t    n_recommended;

    /* Cuánto del total se propone dejar en el núcleo. No es una predicción:
     * es una decisión de diseño que se explica por escrito. */
    double    core_weight;
    char      rationale[600];

    /* La comparación que de verdad importa: qué coste anual tiene el núcleo
     * frente a lo que cuesta operar la parte de acciones. */
    double    core_cost_annual;
} CorePlan;

/* Evalúa todos los fondos marcados como ETF en la base y arma el núcleo.
 * `core_weight` es la fracción del total destinada al núcleo (0 a 1). */
Err core_build(Arena *a, Db *db, Date as_of, const Portfolio *pf,
               double core_weight, Cents investable, CorePlan *out);

#endif
