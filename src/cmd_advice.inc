/* cmd_advice.inc — el comando principal: que hacer y por que.
 *
 * Todo lo demás del sistema (fichas, screen, score, rebalance) son piezas. Esto
 * es lo que las junta en algo que se puede leer y discutir. */

static void adv_print_reasons(const char *title, const char (*r)[220], int n,
                              char bullet)
{
    if (n <= 0) return;
    printf("    %s\n", title);
    for (int i = 0; i < n; i++) printf("      %c %s\n", bullet, r[i]);
}

static int cmd_advice(const Options *o, int argc, char **argv)
{
    Cents new_cash = 0;
    Date asof = 0;
    int top = 15;
    double core_pct = -1;   /* negativo = el de por defecto */
    bool verbose_reasons = true;
    char html_path[512] = "";

    for (int i = 0; i < argc; i++) {
        const char *k = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(k, "--cash") == 0 && v)     { bool ok; new_cash = parse_money(v, &ok); i++; }
        else if (strcmp(k, "--core") == 0 && v) { core_pct = atof(v) / 100.0; i++; }
        else if (strcmp(k, "--no-core") == 0)   { core_pct = 0; }
        else if (strcmp(k, "--top") == 0 && v) { top = atoi(v); i++; }
        else if (strcmp(k, "--short") == 0)    { verbose_reasons = false; }
        else if (strcmp(k, "--asof") == 0 && v) {
            if (date_parse(v, &asof) != OK) { fprintf(stderr, "fecha invalida: %s\n", v); return 2; }
            i++;
        }
        else if (strcmp(k, "--html") == 0) {
            if (v && v[0] != '-') { snprintf(html_path, sizeof html_path, "%s", v); i++; }
            else { mkdir_out(); snprintf(html_path, sizeof html_path, "informes/recomendaciones.html"); }
        }
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("advice", e); return 1; }

    Arena a;
    if (arena_init(&a, 768u << 20, "advice") != OK) { db_close(&db); return 1; }

    AdviceReport ar;
    e = advice_build(&a, &db, asof, new_cash, top, core_pct, &ar);
    if (e != OK) {
        print_err("advice", e);
        LOG_E("hacen falta datos: ejecuta 'invest fetch', 'invest facts' y 'invest profile'");
        arena_free(&a); db_close(&db); return 1;
    }

    puts("\n== QUE HACER CON TU DINERO ================================================\n");
    printf("  %s\n\n", ar.portfolio_headline);

    if (ar.n_notes > 0) {
        puts("  La cartera en conjunto (esto importa mas que cualquier orden suelta):");
        for (int i = 0; i < ar.n_notes; i++) printf("    * %s\n", ar.portfolio_notes[i]);
        puts("");
    }

    if (ar.has_core && ar.core.n_recommended > 0) {
        puts("  EL NUCLEO (lo primero, y lo que mas pesa)");
        puts("  ------------------------------------------------------------------------");
        for (size_t i = 0; i < ar.core.n; i++) {
            const CoreFund *f = &ar.core.fund[i];
            if (!f->recommended) continue;
            printf("    %-8s %-42.42s  %.0f%% de la cartera\n",
                   f->ticker, f->name, f->weight_target * 100.0);
            printf("    %s\n", f->headline);
            if (f->amount > 0)
                printf("    Comprar: %.0f participaciones a %.2f = %.2f EUR\n",
                       f->qty, (double)f->price / 100.0, (double)f->amount / 100.0);
            for (int j = 0; j < f->n_pros; j++) printf("      + %s\n", f->pros[j]);
            for (int j = 0; j < f->n_cons; j++) printf("      - %s\n", f->cons[j]);
        }
        puts("");
        puts("  LA SELECCION DE ACCIONES (el resto)");
        puts("  ------------------------------------------------------------------------");
    }

    printf("  %-14s %-8s %-30s %-16s %6s  %s\n",
           "QUE HACER", "TICKER", "EMPRESA", "SECTOR", "CONV.", "PESO -> OBJETIVO");
    puts("  -----------------------------------------------------------------"
         "-----------------------");
    for (size_t i = 0; i < ar.n; i++) {
        const Advice *ad = &ar.item[i];
        char w[32];
        if (ad->in_portfolio || ad->weight_target > 0)
            snprintf(w, sizeof w, "%.1f%% -> %.1f%%",
                     ad->weight_now * 100.0, ad->weight_target * 100.0);
        else snprintf(w, sizeof w, "-");
        printf("  %-14s %-8s %-30.30s %-16.16s %5d   %s\n",
               advice_kind_short(ad->kind), ad->ticker, ad->name,
               ad->sector[0] ? ad->sector : "-", ad->conviction, w);
    }

    if (verbose_reasons) {
        puts("\n== EL ARGUMENTO DE CADA UNA ==============================================");
        puts("   Los percentiles estan calculados DENTRO del sector de cada empresa:");
        puts("   un EV/EBIT de 8x es caro en un banco y barato en software.\n");
        for (size_t i = 0; i < ar.n; i++) {
            const Advice *ad = &ar.item[i];
            printf("  %s  -  %s\n", ad->ticker, ad->name);
            printf("    %s | puesto %d | conviccion %d/100\n",
                   advice_kind_name(ad->kind), ad->rank, ad->conviction);
            printf("    %s\n", ad->headline);
            if (ad->amount > 0)
                printf("    Operacion: %.0f acciones a %.2f = %.2f EUR\n",
                       ad->qty, (double)ad->price / 100.0, (double)ad->amount / 100.0);
            if (ad->tax_if_sold > 0)
                printf("    Impuesto si vendes: %.2f EUR (lotes FIFO)\n",
                       (double)ad->tax_if_sold / 100.0);
            adv_print_reasons("A favor:", ad->pros, ad->n_pros, '+');
            adv_print_reasons("En contra:", ad->cons, ad->n_cons, '-');
            puts("");
        }
    }

    if (html_path[0]) {
        if (report_advice_html(&a, &ar, new_cash, html_path) == OK)
            LOG_I("informe HTML: %s", html_path);
        else print_err("html", ERR_IO);
    }

    puts("  Son PROPUESTAS de un modelo, no ordenes ni asesoramiento. El sistema no");
    puts("  conoce tu horizonte, tu situacion fiscal completa ni lo que de verdad");
    puts("  aguantarias en una caida del 40%. Revisa cada idea antes de ejecutar nada.\n");

    arena_free(&a);
    db_close(&db);
    return 0;
}
