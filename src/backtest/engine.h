/* engine.h — motor de backtest.
 *
 * Todo el diseño de este fichero está orientado a UNA cosa: que el resultado
 * no mienta. Las reglas, por orden de importancia:
 *
 * 1. POINT-IN-TIME. En la fecha t sólo se consulta lo publicado antes de t,
 *    más un retardo de seguridad. El resto del sistema ya lo soporta
 *    (`as_of` atraviesa universe, factor y fin_load); aquí sólo hay que no
 *    estropearlo.
 *
 * 2. EJECUCIÓN AL DÍA SIGUIENTE. Se calcula la señal con el cierre de t y se
 *    ejecuta al precio de t+1. Un backtest que compra al cierre del día que
 *    calcula la señal se regala cerca de un punto anual.
 *
 * 3. COSTES E IMPUESTOS REALES, con lotes FIFO como en la cartera de verdad.
 *
 * 4. SE CUENTA CADA EJECUCIÓN. El contador alimenta el Deflated Sharpe.
 *
 * LIMITACIÓN QUE HAY QUE TENER PRESENTE: el universo actual son empresas que
 * hoy siguen cotizando. Eso es survivorship bias y infla el resultado entre 1 y
 * 4 puntos anuales. El informe lo dice en grande porque no se puede arreglar
 * con código, sólo con datos de empresas deslistadas. */
#ifndef INVEST_BT_ENGINE_H
#define INVEST_BT_ENGINE_H

#include "../model/factor.h"
#include "../model/optimize.h"
#include "../model/universe.h"
#include "costs.h"
#include "metrics.h"

typedef struct {
    Date       from, to;
    int        rebalance_months;   /* 3 = trimestral */
    OptMethod  method;
    int        top_n;
    double     max_weight;
    Cents      initial_capital;
    CostModel  costs;
    FactorWeights factors;
    UniverseFilters filters;

    /* Bandas de rebalanceo. Sin ellas el motor persigue el peso objetivo al
     * decimal cada trimestre, y la rotacion se dispara: la friccion se come el
     * resultado antes de que el modelo tenga ocasion de aportar nada. */
    double band_absolute;
    double band_relative;
    bool   use_bands;

    /* Histeresis en la SELECCION, no solo en los pesos.
     *
     * El doc 04 §4 lo prescribe y el motor no lo aplicaba: una posicion en
     * cartera no se vende porque haya salido del top N, sino cuando cae por
     * debajo de un umbral mas laxo. Sin esto, el top-10 de 43 candidatos cambia
     * mucho cada trimestre y fuerza posiciones enteras en vez de ajustes: el
     * primer backtest salio con un 239% de rotacion anual. */
    double keep_rank_multiple;   /* 2.0 = se mantiene mientras siga en el top 2N */
    bool   use_selection_hysteresis;

    /* --- Palancas para los tests de robustez --- */
    int      signal_lag_days;  /* retardo extra de la señal; >0 degrada a propósito */
    bool     random_scores;    /* control: puntuar al azar en vez de con el modelo */
    unsigned seed;
    bool     quiet;
} BacktestConfig;

void bt_default_config(BacktestConfig *c);

/* Cuantas veces acierta el modelo, no solo cuanto gana.
 *
 * Una estrategia puede ganar dinero acertando el 30% de las veces si los
 * aciertos son enormes, y puede perderlo acertando el 70% si los fallos lo son.
 * Las dos cosas hay que verlas.
 *
 * `beat_bench` es la medida honesta: ganar un 5% mientras el indice ganaba un
 * 20% es perder, aunque la posicion se cerrara en verde. */
typedef struct {
    size_t n_closed;             /* ventas evaluadas */
    size_t n_win, n_loss;        /* en dinero */
    size_t n_beat_bench, n_lag_bench;
    double hit_rate;             /* n_win / n_closed */
    double hit_rate_vs_bench;    /* n_beat_bench / (beat + lag) */
    double avg_win, avg_loss;    /* rentabilidad media del acierto y del fallo */
    double best, worst;
    double profit_factor;        /* suma de ganancias / suma de perdidas */
    double avg_hold_days;
    double expectancy;           /* rentabilidad media por operacion cerrada */
} TradeStats;

typedef struct {
    EquityCurve equity;
    EquityCurve benchmark;      /* buy & hold del benchmark, con los mismos costes */
    bool        has_benchmark;

    size_t n_rebalances, n_trades, n_buys, n_sells;
    Cents  total_costs, total_taxes;
    double avg_turnover;        /* por rebalanceo */
    double turnover_annual;
    size_t avg_positions;

    Date   first, last;
    Cents  final_value;
    int    trial_number;        /* cuántos backtests van lanzados */
    TradeStats trades;
} BacktestResult;

Err bt_run(Arena *a, Db *db, const BacktestConfig *cfg, const char *benchmark_ticker,
           BacktestResult *out);

#endif
