/* cmd_rebalance.inc — comando de construcción de cartera. */

static int cmd_rebalance(const Options *o, int argc, char **argv)
{
    Cents new_cash = 0;
    OptMethod method = OPT_INVVOL;
    Date asof = 0;
    bool compare = false;
    int top = 20;

    RebalanceRules rules;
    rules_default(&rules);
    OptConstraints oc;
    opt_default_constraints(&oc);
    char html_path[512] = "";

    for (int i = 0; i < argc; i++) {
        const char *k = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(k, "--cash") == 0 && v)        { bool ok; new_cash = parse_money(v, &ok); i++; }
        else if (strcmp(k, "--method") == 0 && v) { method = opt_method_parse(v); i++; }
        else if (strcmp(k, "--top") == 0 && v)    { top = atoi(v); i++; }
        else if (strcmp(k, "--max-weight") == 0 && v) { oc.max_weight = atof(v); i++; }
        else if (strcmp(k, "--no-sells") == 0)    { rules.allow_sells = false; }
        else if (strcmp(k, "--html") == 0) {
            if (v && v[0] != '-') { snprintf(html_path, sizeof html_path, "%s", v); i++; }
            else { mkdir_out(); snprintf(html_path, sizeof html_path, "informes/rebalanceo.html"); }
        }
        else if (strcmp(k, "--compare") == 0)     { compare = true; }
        else if (strcmp(k, "--asof") == 0 && v)   {
            if (date_parse(v, &asof) != OK) { fprintf(stderr, "fecha invalida: %s\n", v); return 2; }
            i++;
        }
    }
    if (method >= OPT__COUNT) {
        fprintf(stderr, "metodo desconocido (equal|invvol|riskparity|markowitz|hrp)\n");
        return 2;
    }
    rules.max_weight = oc.max_weight;

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("rebalance", e); return 1; }

    Arena a;
    if (arena_init(&a, 512u << 20, "rebalance") != OK) { db_close(&db); return 1; }

    /* 1. Universo y score. */
    UniverseFilters filters;
    universe_default_filters(&filters);
    Universe u;
    e = universe_build(&a, &db, asof, &filters, "SPY", &u);
    if (e != OK || u.n_cand == 0) {
        LOG_E("sin universo: ejecuta 'invest fetch', 'invest facts' y 'invest profile'");
        arena_free(&a); db_close(&db); return 1;
    }

    FactorWeights fw;
    factor_default_weights(&fw);
    FactorScore *fs = ARENA_ARR(&a, FactorScore, u.n_cand);
    if (!fs || factor_score_all(&a, u.cand, u.n_cand, &fw, fs) != OK) {
        arena_free(&a); db_close(&db); return 1;
    }

    /* 2. Seleccionar los mejores elegibles. */
    size_t *pick = ARENA_ARR(&a, size_t, u.n_cand);
    if (!pick) { arena_free(&a); db_close(&db); return 1; }
    size_t npick = 0;
    for (int rank = 1; rank <= (int)u.n_cand && (int)npick < top; rank++)
        for (size_t i = 0; i < u.n_cand; i++)
            if (fs[i].rank == rank && fs[i].eligible) { pick[npick++] = i; break; }

    if (npick < 2) {
        LOG_E("solo %zu candidatos elegibles: no hay cartera que construir", npick);
        arena_free(&a); db_close(&db); return 1;
    }

    /* 3. Covarianza de los seleccionados. */
    RetSeries *series = ARENA_ARR(&a, RetSeries, npick);
    const char **tickers = ARENA_ARR(&a, const char *, npick);
    int *sect = ARENA_ARR(&a, int, npick);
    double *expected = ARENA_ARR(&a, double, npick);
    if (!series || !tickers || !sect || !expected) { arena_free(&a); db_close(&db); return 1; }

    size_t k = 0;
    size_t *kept = ARENA_ARR(&a, size_t, npick);
    for (size_t i = 0; i < npick; i++) {
        const Candidate *c = &u.cand[pick[i]];
        Bar *bars = NULL;
        size_t nb = 0;
        if (db_price_load(&db, &a, c->instrument_id, 0, asof, &bars, &nb) != OK || nb < 260)
            continue;
        if (ret_build(&a, bars, nb, &series[k], NULL) != OK) continue;
        tickers[k] = c->ticker;
        sect[k] = (int)c->sector;
        /* El score hace de retorno esperado RELATIVO para Markowitz, escalado
         * con mucha prudencia: son percentiles, no predicciones. */
        expected[k] = (fs[pick[i]].composite - 0.5) * 0.04;
        kept[k] = pick[i];
        k++;
    }
    if (k < 2) {
        LOG_E("no hay suficientes series de precios para construir la cartera");
        arena_free(&a); db_close(&db); return 1;
    }

    CovMatrix cov;
    e = cov_build(&a, series, k, true, COV_DEFAULT_LOOKBACK, &cov);
    if (e != OK) { print_err("rebalance", e); arena_free(&a); db_close(&db); return 1; }

    if (compare) {
        rb_print_method_comparison(&a, &cov, tickers, k, expected, sect, &oc);
        arena_free(&a); db_close(&db); return 0;
    }

    /* 4. Pesos objetivo. */
    double *w = ARENA_ARR(&a, double, k);
    if (!w || opt_weights(&a, method, &cov, expected, sect, &oc, w) != OK) {
        arena_free(&a); db_close(&db); return 1;
    }

    /* Los pesos se devuelven sobre los k seleccionados; hay que llevarlos al
     * indice del universo completo para que rules los cruce con la cartera. */
    double *targets = ARENA_ARR(&a, double, u.n_cand);
    if (!targets) { arena_free(&a); db_close(&db); return 1; }
    for (size_t i = 0; i < u.n_cand; i++) targets[i] = 0.0;
    for (size_t i = 0; i < k; i++) targets[kept[i]] = w[i];

    /* 5. Cartera actual y plan. */
    Portfolio pf;
    e = book_build(&a, &db, asof, &pf);
    if (e != OK) { print_err("rebalance", e); arena_free(&a); db_close(&db); return 1; }

    TaxScale scale;
    tax_es_default_scale(&scale);

    RebalancePlan plan;
    e = rules_build_plan(&a, &db, &pf, u.cand, fs, u.n_cand, targets, new_cash,
                         &rules, &scale, &plan);
    if (e != OK) { print_err("rebalance", e); arena_free(&a); db_close(&db); return 1; }

    printf("\nUniverso: %zu candidatos, %zu elegibles, %zu seleccionados para la cartera.\n",
           u.n_cand, npick, k);
    rb_print_plan(&plan, &rules, method, new_cash, asof);

    if (html_path[0]) {
        if (report_rebalance_html(&a, &plan, &rules, method, new_cash, asof, html_path) == OK)
            LOG_I("informe HTML: %s", html_path);
        else print_err("html", ERR_IO);
    }

    arena_free(&a);
    db_close(&db);
    return 0;
}
