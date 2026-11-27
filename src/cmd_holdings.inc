/* cmd_holdings.inc — que hacer con lo que YA tienes. */

static int cmd_holdings(const Options *o, int argc, char **argv)
{
    Cents cash = 0;
    Date asof = 0;
    char html_path[512] = "";
    for (int i = 0; i < argc; i++) {
        const char *k = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(k, "--cash") == 0 && v) { bool ok; cash = parse_money(v, &ok); i++; }
        else if (strcmp(k, "--html") == 0) {
            if (v && v[0] != '-') { snprintf(html_path, sizeof html_path, "%s", v); i++; }
            else { mkdir_out(); snprintf(html_path, sizeof html_path, "informes/que-hacer.html"); }
        }
        else if (strcmp(k, "--asof") == 0 && v) {
            if (date_parse(v, &asof) != OK) { fprintf(stderr, "fecha invalida\n"); return 2; }
            i++;
        }
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("holdings", e); return 1; }

    Arena a;
    if (arena_init(&a, 768u << 20, "holdings") != OK) { db_close(&db); return 1; }

    HoldingsReview hr;
    e = holdings_review(&a, &db, asof, cash, &hr);
    if (e != OK) { print_err("holdings", e); arena_free(&a); db_close(&db); return 1; }

    puts("\n== QUE HACER CON LO QUE YA TIENES =========================================\n");
    printf("  %s\n\n", hr.headline);
    printf("  Invertido %.2f EUR   Efectivo %.2f EUR   TOTAL %.2f EUR\n\n",
           (double)hr.invested / 100.0, (double)hr.cash / 100.0,
           (double)hr.total_value / 100.0);

    if (hr.n == 0) {
        puts("  No hay posiciones registradas.\n");
        arena_free(&a); db_close(&db); return 0;
    }

    for (int i = 0; i < hr.n_notes; i++) printf("  * %s\n\n", hr.notes[i]);

    printf("  %-10s %-10s %-34s %7s %10s  %s\n",
           "QUE HACER", "TICKER", "QUE ES", "PESO", "GANANCIA", "");
    puts("  -------------------------------------------------------------------------");
    for (size_t i = 0; i < hr.n; i++) {
        const Holding *h = &hr.item[i];
        printf("  %-10s %-10s %-34.34s %6.1f%% %+9.1f%%\n",
               hold_verdict_name(h->verdict), h->ticker, h->name,
               h->weight * 100.0, IS_NA(h->gain_pct) ? 0.0 : h->gain_pct * 100.0);
    }

    puts("\n== EL ANALISIS DE CADA UNA ================================================\n");
    for (size_t i = 0; i < hr.n; i++) {
        const Holding *h = &hr.item[i];
        printf("  %s  -  %s\n", h->ticker, h->name);
        printf("    %s: %s\n", hold_verdict_name(h->verdict), h->headline);
        if (h->amount_action > 0)
            printf("    Ampliacion sugerida: %.0f mas a %.2f = %.2f EUR\n",
                   h->qty_action, (double)h->price / 100.0,
                   (double)h->amount_action / 100.0);
        for (int j = 0; j < h->n_pros; j++) printf("      + %s\n", h->pros[j]);
        for (int j = 0; j < h->n_cons; j++) printf("      - %s\n", h->cons[j]);
        printf("    Valor %.2f EUR | ganancia %.2f EUR | impuesto si vendes %.2f EUR\n",
               (double)h->market_value / 100.0, (double)h->unrealized / 100.0,
               (double)h->tax_if_sold / 100.0);
        if (!IS_NA(h->ret_12m) || !IS_NA(h->volatility))
            printf("    12 meses %+.1f%% | volatilidad %.0f%% | peor caida %.0f%% | "
                   "frente a su maximo %+.1f%%\n",
                   IS_NA(h->ret_12m) ? 0.0 : h->ret_12m * 100.0,
                   IS_NA(h->volatility) ? 0.0 : h->volatility * 100.0,
                   IS_NA(h->max_dd) ? 0.0 : h->max_dd * 100.0,
                   IS_NA(h->from_52w_high) ? 0.0 : h->from_52w_high * 100.0);
        printf("    Juzgado con: %s\n\n", h->judged_on);
    }

    /* EL PLAN DE COMPRA: la respuesta a "tengo X euros, que compro". */
    {
        AdviceReport ar;
        bool have_ar = advice_build(&a, &db, asof, cash, 12, -1, &ar) == OK;
        PurchasePlan pp;
        bool have_pp = have_ar && plan_build(&a, &db, &ar, &hr, cash, &pp) == OK;
        if (have_pp) {
            char b1[48], b2[48], b3[48], qb[32];
            puts("== TU PLAN DE COMPRA ======================================================\n");
            printf("  %s\n\n", pp.headline);

            for (int i = 0; i < pp.n_orders; i++) {
                const PlanOrder *po = &pp.order[i];
                printf("  %d) COMPRA %s EUR de %s\n", po->order,
                       money_format(po->amount, b1, sizeof b1), po->ticker);
                printf("     %s\n", po->name);
                printf("     %s titulos x %s EUR  +  %s de comision  =  %s EUR\n",
                       qty_format(po->qty, qb, sizeof qb),
                       money_format(po->price, b1, sizeof b1),
                       money_format(po->commission, b2, sizeof b2),
                       money_format(po->total, b3, sizeof b3));
                printf("     Donde: %s, en %s\n", po->market, po->currency);
                printf("     La comision es el %.2f%% de la orden\n", po->commission_pct * 100.0);
                if (!IS_NA(po->corr_portfolio))
                    printf("     Solapamiento con tu cartera: correlacion %.2f  (%s)\n",
                           po->corr_portfolio,
                           po->corr_portfolio > 0.80 ? "alto, diversifica poco"
                           : po->corr_portfolio < 0.40 ? "bajo, diversifica bien"
                           : "medio");
                printf("     Por que: %s\n\n", po->why);
            }

            if (pp.n_orders > 0) {
                printf("  TOTAL: %s EUR  (comisiones %s EUR, te sobran %s EUR)\n\n",
                       money_format(pp.spent, b1, sizeof b1),
                       money_format(pp.commission_total, b2, sizeof b2),
                       money_format(pp.leftover, b3, sizeof b3));
            }

            printf("  %s\n\n", pp.when);

            if (pp.n_later > 0) {
                puts("  PARA LA SIGUIENTE APORTACION (en este orden):");
                for (int i = 0; i < pp.n_later; i++)
                    printf("     %-10s %-34.34s  %s\n", pp.later[i].ticker,
                           pp.later[i].name, pp.later[i].why);
                puts("");
            }
            for (int i = 0; i < pp.n_notes; i++) printf("  * %s\n\n", pp.notes[i]);
        }

        /* El informe: el plan, lo que tienes y lo que podrias comprar. Es la
         * misma pagina que abre la ventana al terminar. */
        if (html_path[0]) {
            if (report_dashboard_html(&a, &hr, have_ar ? &ar : NULL,
                                      have_pp ? &pp : NULL, cash, html_path) == OK)
                LOG_I("informe: %s", html_path);
            else print_err("html", ERR_IO);
        }
    }

    puts("  NO es asesoramiento financiero: es la salida de un modelo con criterios");
    puts("  escritos. Revisa cada uno antes de hacer nada.\n");

    arena_free(&a);
    db_close(&db);
    return 0;
}
