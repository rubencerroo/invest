#include "rebalance.h"
#include "../analytics/stats.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void hr(const char *title)
{
    printf("\n== %s ", title);
    for (size_t i = strlen(title) + 4; i < 96; i++) putchar('=');
    putchar('\n');
}

void rb_print_plan(const RebalancePlan *plan, const RebalanceRules *r,
                   OptMethod method, Cents new_cash, Date as_of)
{
    char d[12];
    printf("\nPLAN DE REBALANCEO — %s\n",
           as_of ? date_format(as_of, d, sizeof d) : "hoy");
    printf("Metodo de pesos: %s   dinero nuevo: %.2f EUR   disponible: %.2f EUR\n",
           opt_method_name(method), (double)new_cash / 100.0,
           (double)plan->cash_available / 100.0);
    printf("Bandas: %.1f p.p. absoluta Y %.0f%% relativa   histeresis: entrar %.0f / salir %.0f\n",
           r->band_absolute * 100.0, r->band_relative * 100.0,
           r->enter_percentile * 100.0, r->exit_percentile * 100.0);

    /* Primero lo que hay que hacer. */
    hr("ORDENES PROPUESTAS");
    size_t acted = 0;
    printf("  %-10s %-9s %9s %10s %12s %10s %8s\n",
           "TICKER", "ACCION", "ACCIONES", "PRECIO", "IMPORTE", "COMIS.", "IMPUESTO");
    for (size_t i = 0; i < plan->n; i++) {
        const Order *o = &plan->order[i];
        if (o->action == ACT_HOLD) continue;
        acted++;
        printf("  %-10s %-9s %9.0f %10.2f %12.2f %10.2f %8.2f%s\n",
               o->ticker, action_name(o->action), o->qty,
               (double)o->price / 100.0, (double)o->value / 100.0,
               (double)o->commission / 100.0, (double)o->tax_cost / 100.0,
               o->wash_sale_risk ? "  !! 2 MESES" : "");
    }
    if (acted == 0)
        puts("\n  Ninguna. La cartera esta dentro de bandas: no tocar nada tambien\n"
             "  es una decision, y normalmente la correcta.");

    if (acted) {
        for (size_t i = 0; i < plan->n; i++) {
            const Order *o = &plan->order[i];
            if (o->action == ACT_HOLD) continue;
            printf("\n  %s %s: %s\n", action_name(o->action), o->ticker, o->reason);
            printf("      peso %.1f%% -> %.1f%%\n", o->w_current * 100.0, o->w_target * 100.0);
            if (o->wash_sale_risk)
                puts("      !! Hay operaciones de este valor dentro de la ventana de 2 meses:\n"
                     "         si la venta es en perdidas, NO computara fiscalmente.");
        }
    }

    /* Lo que se ha decidido NO hacer, que es igual de importante. */
    if (plan->sells_suppressed) {
        hr("VENTAS DESCARTADAS POR COSTE");
        printf("  %zu posiciones estan por encima de su peso objetivo pero NO se venden:\n",
               plan->n_suppressed);
        puts("  el impuesto y las comisiones superan a la mejora esperada.\n");
        for (size_t i = 0; i < plan->n; i++) {
            const Order *o = &plan->order[i];
            if (o->action != ACT_HOLD || o->drift < r->band_absolute) continue;
            if (!o->reason[0] || strstr(o->reason, "costaria") == NULL) continue;
            printf("  %-10s %s\n", o->ticker, o->reason);
        }
        puts("\n  Esto no es un fallo del modelo: es el modelo funcionando. Con un\n"
             "  marginal del 21%, la mayoria de rotaciones que propone un score no\n"
             "  llegan a compensar lo que cuestan.");
    }

    hr("RESUMEN");
    printf("  %-30s %zu compras, %zu ventas\n", "Operaciones", plan->n_buys, plan->n_sells);
    printf("  %-30s %.2f EUR\n", "Efectivo disponible",
           (double)plan->cash_available / 100.0);
    printf("  %-30s %.2f EUR   (neto de ventas y compras)\n", "Efectivo empleado",
           (double)plan->cash_used / 100.0);
    printf("  %-30s %.2f EUR\n", "Efectivo restante",
           (double)(plan->cash_available - plan->cash_used) / 100.0);
    printf("  %-30s %.2f EUR\n", "Comisiones", (double)plan->total_commissions / 100.0);
    printf("  %-30s %.2f EUR\n", "Impuestos a pagar", (double)plan->total_tax / 100.0);
    printf("  %-30s %.1f%% de la cartera\n", "Rotacion", plan->turnover * 100.0);

    if (plan->turnover > 0.30)
        puts("\n  !! Rotacion por encima del 30%: revisa si el modelo se esta\n"
             "     persiguiendo a si mismo. La rotacion alta es el enemigo fiscal.");

    puts("\nEsto NO es asesoramiento financiero. Son ordenes PROPUESTAS por un modelo");
    puts("con supuestos explicitos: revisalas una a una antes de ejecutar nada.");
    puts("El sistema no ejecuta ordenes ni se conecta a ningun broker.");
}

void rb_print_method_comparison(Arena *a, const CovMatrix *cov,
                                const char **tickers, size_t n,
                                const double *expected, const int *sector,
                                const OptConstraints *c)
{
    hr("COMPARATIVA DE METODOS DE ASIGNACION");
    puts("  1/N es el baseline honesto: la literatura muestra que es muy dificil");
    puts("  de batir fuera de muestra. Cualquier metodo mas complejo tiene que");
    puts("  demostrar que aporta algo, no suponerse mejor por ser mas sofisticado.\n");

    double *w = ARENA_ARR(a, double, n);
    if (!w) return;

    printf("  %-12s %10s %10s %10s   %s\n",
           "METODO", "VOL.", "DIV.RATIO", "POS.EFEC.", "PESO MAXIMO");
    for (int m = 0; m < OPT__COUNT; m++) {
        if (opt_weights(a, (OptMethod)m, cov, expected, sector, c, w) != OK) continue;

        RiskDecomp rd;
        if (cov_risk_decomp(a, cov, w, &rd) != OK) continue;

        double wmax = 0;
        size_t imax = 0;
        for (size_t i = 0; i < n; i++) if (w[i] > wmax) { wmax = w[i]; imax = i; }

        printf("  %-12s %9.2f%% %10.2f %10.2f   %s %.1f%%\n",
               opt_method_name((OptMethod)m), rd.port_vol * 100.0,
               rd.diversification_ratio, rd.effective_n,
               tickers && tickers[imax] ? tickers[imax] : "-", wmax * 100.0);
    }
    puts("\n  Menor volatilidad no significa mejor: significa distinta. Lo que importa");
    puts("  es la rentabilidad ajustada al riesgo DESPUES de costes, y eso solo lo");
    puts("  puede decir el backtest de la fase 4.");
}
