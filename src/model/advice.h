/* advice.h — el producto: recomendaciones razonadas, no fichas de datos.
 *
 * La diferencia con un buscador de acciones es toda la gracia del sistema.
 * Yahoo Finance ya te dice el PER de Apple. Lo que no te dice es:
 *
 *   - si ese PER es alto o bajo PARA SU SECTOR y en qué percentil cae;
 *   - si la empresa merece la pena una vez cruzas valoración con calidad,
 *     momentum, riesgo y crecimiento a la vez;
 *   - qué hacer con TU cartera concreta, contando el impuesto que pagarías;
 *   - y por qué, en una frase que puedas discutir.
 *
 * Este módulo convierte los números que ya calcula el sistema en decisiones
 * con su argumento escrito. Cada recomendación lleva:
 *   - una acción (comprar, ampliar, mantener, vigilar, recortar, vender, evitar)
 *   - una convicción de 0 a 100
 *   - un titular en una frase
 *   - los motivos A FAVOR, cada uno con su dato y su comparación sectorial
 *   - los motivos EN CONTRA, que son los que de verdad hay que leer
 *
 * No es asesoramiento financiero: es la salida de un modelo con supuestos
 * explícitos. El sistema no sabe cuál es tu horizonte, tu situación fiscal
 * completa ni tu tolerancia real a una caída del 40%. */
#ifndef INVEST_ADVICE_H
#define INVEST_ADVICE_H

#include "../model/factor.h"
#include "../model/rules.h"
#include "../model/universe.h"
#include "../model/core.h"
#include "../portfolio/book.h"

typedef enum {
    ADV_BUY = 0,    /* entrar: no la tienes y merece la pena */
    ADV_ADD,        /* ampliar: la tienes pero por debajo de su peso */
    ADV_HOLD,       /* mantener: está bien y en su sitio */
    ADV_WATCH,      /* vigilar: buena empresa, pero aún no */
    ADV_TRIM,       /* recortar: se ha pasado de peso */
    ADV_SELL,       /* salir: la tesis se ha roto */
    ADV_AVOID,      /* evitar: puntúa pero tiene un defecto que la descalifica */
    ADV__COUNT
} AdviceKind;

const char *advice_kind_name(AdviceKind k);
const char *advice_kind_short(AdviceKind k);

#define ADV_MAX_REASONS 7

typedef struct {
    char        ticker[24];
    char        name[128];
    char        sector[48];
    AdviceKind  kind;
    int         conviction;        /* 0-100 */
    int         rank;              /* puesto en el universo */

    bool        in_portfolio;
    double      weight_now, weight_target;
    Cents       amount;            /* importe sugerido de la operación */
    double      qty;
    Cents       price;
    Cents       tax_if_sold;

    char        headline[200];
    char        pros[ADV_MAX_REASONS][220];
    int         n_pros;
    char        cons[ADV_MAX_REASONS][220];
    int         n_cons;

    /* Datos de apoyo, para la tabla y el informe. */
    double      score, value, quality, momentum, lowvol, growth;
    double      ev_ebit, ev_ebit_sector, roic, roic_sector;
    double      fcf_yield, oper_margin, mom_12_1, volatility, revenue_cagr_5;
    int         f_score;
} Advice;

typedef struct {
    Advice *item;
    size_t  n;

    /* Diagnóstico de la cartera en conjunto, que es tan importante como la
     * selección de valores: de nada sirve elegir bien si acabas con el 60%
     * en un sector. */
    char    portfolio_notes[8][600];
    int     n_notes;
    char    portfolio_headline[220];

    /* El nucleo indexado. Va aparte de `item` a proposito: un ETF no se puede
     * puntuar con el mismo modelo, y mezclarlos en una sola lista invitaria a
     * compararlos como si fueran comparables. */
    CorePlan core;
    bool     has_core;

    size_t  n_buy, n_add, n_hold, n_watch, n_trim, n_sell, n_avoid;
    Cents   cash_available, cash_to_deploy;
    double  current_vol, target_vol;
} AdviceReport;

/* Ejecuta el pipeline completo (universo, score, pesos, cartera, fiscalidad)
 * y devuelve las recomendaciones ya razonadas. */
/* `core_pct` es la fraccion del total destinada al nucleo indexado (0 a 1).
 * Un valor negativo usa el de por defecto. */
Err advice_build(Arena *a, Db *db, Date as_of, Cents new_cash,
                 int top_n, double core_pct, AdviceReport *out);

#define ADVICE_DEFAULT_CORE 0.60

#endif
