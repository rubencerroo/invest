#include "backtest.h"
#include "../analytics/stats.h"
#include "../core/log.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void hr(const char *t)
{
    printf("\n== %s ", t);
    for (size_t i = strlen(t) + 4; i < 92; i++) putchar('=');
    putchar('\n');
}

static const char *pf(double v, char *b, size_t n)
{
    if (IS_NA(v)) snprintf(b, n, "%8s", "n/d");
    else          snprintf(b, n, "%7.2f%%", v * 100.0);
    return b;
}

void bt_print_result(Arena *a, Db *db, const BacktestConfig *cfg,
                     const BacktestResult *r, int trials)
{
    char d1[12], d2[12], b1[24], b2[24];

    printf("\nBACKTEST  %s .. %s\n",
           date_format(r->first, d1, sizeof d1), date_format(r->last, d2, sizeof d2));
    printf("Metodo %s · top %d · rebalanceo cada %d meses · peso max %.0f%%\n",
           opt_method_name(cfg->method), cfg->top_n, cfg->rebalance_months,
           cfg->max_weight * 100.0);
    printf("Capital inicial %.2f EUR · impuestos %s · costes x%.2f\n",
           (double)cfg->initial_capital / 100.0,
           cfg->costs.apply_taxes ? "SI" : "no", cfg->costs.stress_multiplier);
    if (cfg->random_scores)
        puts(">> CONTROL ALEATORIO: la senal es ruido, no el modelo.");
    if (cfg->signal_lag_days)
        printf(">> SENAL RETRASADA %d dias extra (test de fuga de futuro).\n",
               cfg->signal_lag_days);

    PerfStats ps;
    if (bt_perf_stats(a, &r->equity, 0.02, &ps) != OK) {
        puts("\nNo se han podido calcular las metricas.");
        return;
    }

    hr("RESULTADO");
    printf("  %-28s %.2f EUR  (x%.2f)\n", "Valor final",
           (double)r->final_value / 100.0, ps.final_multiple);
    printf("  %-28s %s\n", "CAGR", pf(ps.cagr, b1, sizeof b1));
    printf("  %-28s %s\n", "Volatilidad", pf(ps.volatility, b1, sizeof b1));
    printf("  %-28s %8.2f\n", "Sharpe", ps.sharpe);
    printf("  %-28s %8.2f\n", "Sortino", ps.sortino);
    printf("  %-28s %8.2f\n", "Calmar", ps.calmar);
    printf("  %-28s %s  (%d dias%s)\n", "Maximo drawdown",
           pf(ps.max_dd, b1, sizeof b1), ps.max_dd_days,
           ps.recovered ? "" : ", SIN recuperar");
    if (ps.recovered)
        printf("  %-28s %d dias\n", "Tiempo de recuperacion", ps.recovery_days);
    printf("  %-28s %s / %s\n", "Mejor / peor anio",
           pf(ps.best_year, b1, sizeof b1), pf(ps.worst_year, b2, sizeof b2));

    hr("COSTES REALES");
    printf("  %-28s %zu (%zu compras, %zu ventas)\n", "Operaciones",
           r->n_trades, r->n_buys, r->n_sells);
    printf("  %-28s %.2f EUR\n", "Comisiones y spread", (double)r->total_costs / 100.0);
    printf("  %-28s %.2f EUR\n", "Impuestos pagados", (double)r->total_taxes / 100.0);
    Cents total_friction = r->total_costs + r->total_taxes;
    printf("  %-28s %.2f EUR  (%.1f%% del capital inicial)\n", "Friccion total",
           (double)total_friction / 100.0,
           100.0 * (double)total_friction / (double)cfg->initial_capital);
    printf("  %-28s %.1f%% anual\n", "Rotacion", r->turnover_annual * 100.0);
    printf("  %-28s %zu\n", "Posiciones medias", r->avg_positions);

    /* Cuantas veces acierta, no solo cuanto gana. Son cosas distintas y las dos
     * hacen falta para saber si fiarse del modelo. */
    const TradeStats *t = &r->trades;
    if (t->n_closed > 0) {
        hr("CUANTAS VECES ACIERTA");
        printf("  %-28s %zu\n", "Posiciones cerradas", t->n_closed);
        printf("  %-28s %.0f%%  (%zu en verde, %zu en rojo)\n", "Acierto en dinero",
               t->hit_rate * 100.0, t->n_win, t->n_loss);
        if (!IS_NA(t->hit_rate_vs_bench))
            printf("  %-28s %.0f%%  (%zu si, %zu no)\n", "Acierto CONTRA EL INDICE",
                   t->hit_rate_vs_bench * 100.0, t->n_beat_bench, t->n_lag_bench);
        printf("  %-28s %s  /  %s\n", "Ganancia / perdida media",
               pf(t->avg_win, b1, sizeof b1), pf(t->avg_loss, b2, sizeof b2));
        printf("  %-28s %s  /  %s\n", "Mejor / peor operacion",
               pf(t->best, b1, sizeof b1), pf(t->worst, b2, sizeof b2));
        if (!IS_NA(t->profit_factor))
            printf("  %-28s %.2f\n", "Factor de beneficio", t->profit_factor);
        printf("  %-28s %s\n", "Resultado medio por operacion",
               pf(t->expectancy, b1, sizeof b1));
        printf("  %-28s %.0f dias\n", "Tiempo medio en cartera", t->avg_hold_days);
        puts("");
        puts("  El acierto en dinero engana: ganar un 5% mientras el indice subia un 20%");
        puts("  cuenta como acierto y fue una mala decision. La linea que importa es la de");
        puts("  CONTRA EL INDICE. Por debajo del 50% el modelo esta restando.");
    }


    /* Contra el indice: es el unico benchmark que importa, porque es el que
     * puedes comprar sin hacer nada. */
    if (r->has_benchmark) {
        RelativeStats rs;
        if (bt_relative_stats(a, &r->equity, &r->benchmark, &rs) == OK) {
            PerfStats bs;
            bt_perf_stats(a, &r->benchmark, 0.02, &bs);

            hr("CONTRA EL INDICE (comprarlo y no tocarlo)");
            printf("  %-28s %s  vs  %s\n", "CAGR",
                   pf(ps.cagr, b1, sizeof b1), pf(bs.cagr, b2, sizeof b2));
            printf("  %-28s %s  vs  %s\n", "Volatilidad",
                   pf(ps.volatility, b1, sizeof b1), pf(bs.volatility, b2, sizeof b2));
            printf("  %-28s %8.2f  vs  %8.2f\n", "Sharpe", ps.sharpe, bs.sharpe);
            printf("  %-28s %s  vs  %s\n", "Maximo drawdown",
                   pf(ps.max_dd, b1, sizeof b1), pf(bs.max_dd, b2, sizeof b2));
            printf("  %-28s %s\n", "Exceso anual", pf(rs.excess_cagr, b1, sizeof b1));
            printf("  %-28s %s\n", "Tracking error", pf(rs.tracking_error, b1, sizeof b1));
            printf("  %-28s %8.2f\n", "Information ratio", rs.information_ratio);
            printf("  %-28s %8.2f\n", "Beta", rs.beta);
            printf("  %-28s %s\n", "Alfa anual", pf(rs.alpha_annual, b1, sizeof b1));
            printf("  %-28s %.0f%% / %.0f%%\n", "Captura alcista / bajista",
                   rs.up_capture * 100.0, rs.down_capture * 100.0);

            if (!IS_NA(rs.excess_cagr)) {
                puts("");
                if (rs.excess_cagr <= 0)
                    puts("  >> La estrategia NO bate al indice. Este es un resultado valido y\n"
                         "     util: te ahorra anios de comisiones e impuestos.");
                else if (rs.excess_cagr > 0.05)
                    puts("  >> Exceso por encima de 5 puntos anuales: DESCONFIA. Revisa el\n"
                         "     survivorship bias y las fugas de futuro antes de creertelo.");
            }
        }
    }

    /* Ano a ano: la media esconde los anios malos, y son los que deciden si
     * aguantas la estrategia. */
    YearReturn *yr = NULL;
    size_t ny = 0;
    if (bt_yearly_returns(a, &r->equity, &yr, &ny) == OK && ny) {
        YearReturn *by = NULL;
        size_t nby = 0;
        if (r->has_benchmark) bt_yearly_returns(a, &r->benchmark, &by, &nby);

        hr("ANIO A ANIO");
        printf("  %-8s %12s %12s %12s\n", "ANIO", "ESTRATEGIA", "INDICE", "DIFERENCIA");
        for (size_t i = 0; i < ny; i++) {
            double bench = NA;
            for (size_t j = 0; j < nby; j++) if (by[j].year == yr[i].year) bench = by[j].ret;
            printf("  %-8d %11.2f%% %11s %11s\n", yr[i].year, yr[i].ret * 100.0,
                   IS_NA(bench) ? "n/d" : (snprintf(b1, sizeof b1, "%.2f%%", bench * 100.0), b1),
                   IS_NA(bench) ? "n/d" : (snprintf(b2, sizeof b2, "%+.2f%%",
                                                    (yr[i].ret - bench) * 100.0), b2));
        }
    }

    /* La metrica incomoda. */
    hr("HONESTIDAD ESTADISTICA");
    double dsr = bt_deflated_sharpe(ps.sharpe, r->equity.n, (size_t)trials,
                                    ps.skew, ps.kurtosis);
    printf("  %-28s %d\n", "Backtests lanzados", trials);
    printf("  %-28s %8.2f  (asimetria %.2f, curtosis %.1f)\n",
           "Sharpe observado", ps.sharpe, ps.skew, ps.kurtosis);
    printf("  %-28s %s\n", "Deflated Sharpe", pf(dsr, b1, sizeof b1));

    /* Se guarda el veredicto para que las recomendaciones puedan decirle al
     * usuario lo que dicen los datos, en vez de una frase fija que envejece. */
    if (db) {
        BacktestVerdict v;
        memset(&v, 0, sizeof v);
        v.excess_cagr = NA;
        v.information_ratio = NA;
        v.deflated_sharpe = dsr;
        v.trials = trials;
        if (r->has_benchmark) {
            RelativeStats rs2;
            if (bt_relative_stats(a, &r->equity, &r->benchmark, &rs2) == OK) {
                v.excess_cagr = rs2.excess_cagr;
                v.information_ratio = rs2.information_ratio;
            }
        }
        v.valid = true;
        bt_verdict_save(db, &v);
    }
    if (!IS_NA(dsr)) {
        if (dsr < 0.95)
            puts("\n  >> Por debajo del 95%: el Sharpe observado NO es distinguible de\n"
                 "     lo que saldria por azar habiendo probado tantas configuraciones.");
        else
            puts("\n  >> Por encima del 95%. Necesario, pero no suficiente: sigue haciendo\n"
                 "     falta pasar la bateria de robustez y un walk-forward.");
    }

    hr("LIMITACIONES DE ESTE BACKTEST");
    puts("  1. SURVIVORSHIP BIAS. El universo son empresas que HOY siguen cotizando.");
    puts("     Las que quebraron o fueron opadas no estan. Esto infla el resultado");
    puts("     entre 1 y 4 puntos anuales y NO se arregla con codigo: hace falta");
    puts("     un dataset con deslistadas (Sharadar SF1, o equivalente).");
    puts("  2. El universo tampoco es point-in-time: usa los tickers cargados hoy,");
    puts("     no los que componian el indice en cada fecha.");
    puts("  3. Sin walk-forward, cualquier parametro que hayas ajustado mirando");
    puts("     este resultado esta sobreajustado por construccion.");
    puts("\n  Mientras 1 y 2 sigan asi, este backtest sirve para DESCARTAR estrategias");
    puts("  malas, no para confirmar que una es buena.");
}

/* --------------------------------------------------------- robustez --- */

typedef struct { const char *name; double cagr, sharpe; bool ok; const char *verdict; } RobRow;

Err bt_run_robustness(Arena *a, Db *db, const BacktestConfig *base,
                      const char *benchmark, double base_cagr)
{
    hr("BATERIA DE ROBUSTEZ");
    puts("  Cada prueba intenta MATAR la estrategia. Sobrevivir a todas no demuestra");
    puts("  que funcione; fallar una sola demuestra que no.\n");
    printf("  %-34s %10s %10s  %s\n", "PRUEBA", "CAGR", "vs BASE", "VEREDICTO");
    printf("  %-34s %9.2f%% %10s  %s\n", "referencia", base_cagr * 100.0, "-", "");

    struct {
        const char *name;
        void (*mod)(BacktestConfig *);
        double tolerance;      /* caida maxima aceptable en puntos de CAGR */
        const char *why;
    } tests[] = {
        { "costes x1,5", NULL, 0.02, "si muere, vivia de los costes" },
        { "senal retrasada 1 mes", NULL, 0.03, "si mejora o no cambia, hay fuga de futuro" },
        { "rebalanceo anual", NULL, 0.04, "no deberia depender del calendario" },
        { "top 10 en vez de top 15", NULL, 0.04, "no deberia depender del numero exacto" },
        { "peso maximo 5%", NULL, 0.04, "no deberia depender del tope" },
        { "CONTROL: senal aleatoria", NULL, 0.0, "la real debe batir claramente a esta" },
    };

    for (size_t i = 0; i < sizeof tests / sizeof *tests; i++) {
        BacktestConfig c = *base;
        c.quiet = true;
        switch (i) {
        case 0: c.costs.stress_multiplier = 1.5; break;
        case 1: c.signal_lag_days = 21; break;
        case 2: c.rebalance_months = 12; break;
        case 3: c.top_n = 10; break;
        case 4: c.max_weight = 0.05; break;
        case 5: c.random_scores = true; break;
        }

        size_t mark = arena_mark(a);
        BacktestResult r;
        double cagr = NA;
        if (bt_run(a, db, &c, benchmark, &r) == OK) {
            PerfStats ps;
            if (bt_perf_stats(a, &r.equity, 0.02, &ps) == OK) cagr = ps.cagr;
        }

        const char *verdict = "?";
        if (IS_NA(cagr)) verdict = "no calculable";
        else if (i == 5) verdict = (base_cagr > cagr + 0.01)
            ? "OK: la senal aporta" : "!! NO bate al azar";
        else if (i == 1) verdict = (cagr < base_cagr - 0.001)
            ? "OK: degrada como debe" : "!! mejora: ver nota";
        else verdict = (base_cagr - cagr <= tests[i].tolerance)
            ? "OK: estable" : "!! muy sensible";

        printf("  %-34s %9.2f%% %+9.2fp  %s\n", tests[i].name,
               IS_NA(cagr) ? 0.0 : cagr * 100.0,
               IS_NA(cagr) ? 0.0 : (cagr - base_cagr) * 100.0, verdict);
        arena_release(a, mark);
    }

    puts("\n  El control aleatorio es la prueba mas dura y la mas barata: si una");
    puts("  cartera puntuada al azar, con las mismas restricciones, rinde parecido,");
    puts("  el merito era de la construccion y del universo, no del modelo.");
    return OK;
}
