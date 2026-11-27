/* holdings.h — revisión de lo que YA tienes.
 *
 * El selector de acciones (advice.h) contesta "qué podría comprar". Esto
 * contesta la otra mitad, que es la que de verdad se pregunta todos los días:
 * **¿qué hago con lo que ya tengo?**
 *
 * Por qué no vale con el modelo de factores para esto:
 *
 * Una cartera real contiene cosas que el modelo de empresas no puede puntuar:
 * un ETF temático, un fondo sectorial, una acción extranjera sin cuentas en la
 * SEC. El sistema no puede encogerse de hombros ante ellas y decir "sin datos":
 * son justamente las posiciones sobre las que el usuario tiene dudas. Así que
 * cada posición se juzga con lo que SÍ se sabe de ella, y el informe dice
 * explícitamente con qué se ha juzgado.
 *
 * Para cualquier instrumento con precios se puede calcular: comportamiento a
 * 1, 3 y 12 meses, volatilidad, peor caída, distancia al máximo del último año,
 * y —lo más importante y lo que nadie mira— cuánto pesa en TU cartera y cuánto
 * te costaría en impuestos deshacerlo. Si además es una empresa del universo
 * puntuado, se le añade todo el análisis fundamental.
 *
 * Nada de esto es asesoramiento: es la salida de un modelo con criterios
 * escritos, que se pueden leer y discutir uno a uno. */
#ifndef INVEST_HOLDINGS_H
#define INVEST_HOLDINGS_H

#include "../data/db.h"
#include "../core/mem.h"
#include "../portfolio/book.h"

typedef enum {
    HOLD_ADD = 0,   /* ampliar: merece más peso del que tiene */
    HOLD_KEEP,      /* mantener: está bien donde está */
    HOLD_TRIM,      /* recortar: pesa demasiado */
    HOLD_SELL,      /* salir: la razón para tenerla ya no está */
    HOLD_WATCH,     /* vigilar: hay algo que no cuadra, pero no urge */
    HOLD__COUNT
} HoldVerdict;

const char *hold_verdict_name(HoldVerdict v);

#define HOLD_MAX_REASONS 7

typedef struct {
    char   ticker[24];
    char   name[128];
    char   sector[64];
    char   kind[16];          /* stock | etf */
    char   role[16];          /* si es fondo: nucleo, sector, factor... */
    char   domicile[8];
    char   coverage[16];
    double expense_ratio;

    /* Tu posición */
    double qty;
    Cents  cost_avg, price, market_value, cost_basis, unrealized;
    double gain_pct, weight;
    Cents  tax_if_sold;
    int    days_held;

    /* Comportamiento: calculable para CUALQUIER cosa que tenga precios */
    double ret_1m, ret_3m, ret_12m, mom_12_1;
    double volatility, max_dd, from_52w_high;
    int    years_history;

    /* Análisis fundamental: sólo si es una empresa del universo puntuado */
    bool   scored;
    double score_pct, value, quality, momentum, lowvol, growth;
    double ev_ebit, ev_ebit_sector, roic, roic_sector;
    int    f_score;

    HoldVerdict verdict;
    int    conviction;
    char   judged_on[160];    /* con qué se ha juzgado: honestidad del metodo */
    char   headline[240];
    char   pros[HOLD_MAX_REASONS][240];  int n_pros;
    char   cons[HOLD_MAX_REASONS][240];  int n_cons;

    /* Qué hacer en concreto, si hay algo que hacer */
    double qty_action;
    Cents  amount_action;
} Holding;

typedef struct {
    Holding *item;
    size_t   n;

    char     headline[400];
    char     notes[8][460];
    int      n_notes;

    Cents    total_value, cash, invested;
    double   total_unrealized_pct;
    double   portfolio_vol;
    size_t   n_add, n_keep, n_trim, n_sell, n_watch;
} HoldingsReview;

/* Revisa todas las posiciones abiertas. `new_cash` es el dinero disponible
 * para ampliar; si es 0 sólo se valora mantener, recortar o salir. */
Err holdings_review(Arena *a, Db *db, Date as_of, Cents new_cash,
                    HoldingsReview *out);

#endif
