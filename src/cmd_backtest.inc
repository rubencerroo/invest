/* cmd_backtest.inc — comando de backtest. */

static int cmd_backtest(const Options *o, int argc, char **argv)
{
    BacktestConfig cfg;
    bt_default_config(&cfg);
    cfg.from = date_from_ymd(2016, 1, 4);
    cfg.to = date_today();

    const char *bench = "SPY";
    bool robustness = false;
    bool walkforward = false;
    char html_path[512] = "";

    for (int i = 0; i < argc; i++) {
        const char *k = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(k, "--from") == 0 && v) {
            if (date_parse(v, &cfg.from) != OK) { fprintf(stderr, "fecha invalida\n"); return 2; }
            i++;
        } else if (strcmp(k, "--to") == 0 && v) {
            if (date_parse(v, &cfg.to) != OK) { fprintf(stderr, "fecha invalida\n"); return 2; }
            i++;
        }
        else if (strcmp(k, "--method") == 0 && v)   { cfg.method = opt_method_parse(v); i++; }
        else if (strcmp(k, "--top") == 0 && v)      { cfg.top_n = atoi(v); i++; }
        else if (strcmp(k, "--rebalance") == 0 && v){ cfg.rebalance_months = atoi(v); i++; }
        else if (strcmp(k, "--max-weight") == 0 && v){ cfg.max_weight = atof(v); i++; }
        else if (strcmp(k, "--capital") == 0 && v)  { bool ok; cfg.initial_capital = parse_money(v, &ok); i++; }
        else if (strcmp(k, "--bench") == 0 && v)    { bench = v; i++; }
        else if (strcmp(k, "--no-taxes") == 0)      { cfg.costs.apply_taxes = false; }
        else if (strcmp(k, "--robustness") == 0)    { robustness = true; }
        else if (strcmp(k, "--walk-forward") == 0)  { walkforward = true; }
        else if (strcmp(k, "--random") == 0)        { cfg.random_scores = true; }
        else if (strcmp(k, "--no-bands") == 0)      { cfg.use_bands = false; }
        else if (strcmp(k, "--no-hysteresis") == 0) { cfg.use_selection_hysteresis = false; }
        else if (strcmp(k, "--html") == 0) {
            if (v && v[0] != '-') { snprintf(html_path, sizeof html_path, "%s", v); i++; }
            else { mkdir_out(); snprintf(html_path, sizeof html_path, "informes/backtest.html"); }
        }
    }
    if (cfg.method >= OPT__COUNT) {
        fprintf(stderr, "metodo desconocido (equal|invvol|riskparity|markowitz|hrp)\n");
        return 2;
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("backtest", e); return 1; }

    Arena a;
    if (arena_init(&a, 1024u << 20, "backtest") != OK) { db_close(&db); return 1; }

    LOG_I("ejecutando backtest... (puede tardar; cada rebalanceo reconstruye el universo)");

    BacktestResult r;
    e = bt_run(&a, &db, &cfg, bench, &r);
    if (e != OK) { print_err("backtest", e); arena_free(&a); db_close(&db); return 1; }

    bt_print_result(&a, &db, &cfg, &r, r.trial_number);

    if (html_path[0]) {
        if (report_backtest_html(&a, &cfg, &r, r.trial_number, html_path) == OK)
            LOG_I("informe HTML: %s", html_path);
        else print_err("html", ERR_IO);
    }

    if (walkforward) {
        /* Walk-forward: tramos sucesivos, cada uno evaluado sin haber mirado
         * los siguientes. Concatenarlos da una curva out-of-sample honesta. */
        puts("\n== WALK-FORWARD ===========================================================");
        puts("  Tramos sucesivos, cada uno evaluado sin haber mirado los siguientes.\n");
        int y0 = date_year(cfg.from), y1 = date_year(cfg.to);
        for (int y = y0 + 2; y <= y1; y += 2) {
            BacktestConfig w = cfg;
            w.quiet = true;
            w.from = date_from_ymd(y, 1, 2);
            w.to = date_from_ymd(y + 1 < y1 ? y + 1 : y1, 12, 31);
            if (w.to > cfg.to) w.to = cfg.to;
            if (w.from >= w.to) continue;

            size_t mark = arena_mark(&a);
            BacktestResult wr;
            if (bt_run(&a, &db, &w, bench, &wr) == OK) {
                PerfStats ps, bs;
                if (bt_perf_stats(&a, &wr.equity, 0.02, &ps) == OK) {
                    double bcagr = NA;
                    if (wr.has_benchmark && bt_perf_stats(&a, &wr.benchmark, 0.02, &bs) == OK)
                        bcagr = bs.cagr;
                    printf("  %d-%d   estrategia %7.2f%%   indice %7.2f%%   dif %+7.2f p.\n",
                           y, date_year(w.to), ps.cagr * 100.0,
                           IS_NA(bcagr) ? 0.0 : bcagr * 100.0,
                           IS_NA(bcagr) ? 0.0 : (ps.cagr - bcagr) * 100.0);
                }
            }
            arena_release(&a, mark);
        }
        puts("\n  Cada tramo es independiente. Si el exceso cambia de signo segun el");
        puts("  tramo, lo que hay es ruido, no una ventaja.");
    }

    if (robustness) {
        PerfStats ps;
        if (bt_perf_stats(&a, &r.equity, 0.02, &ps) == OK)
            bt_run_robustness(&a, &db, &cfg, bench, ps.cagr);
    }

    LOG_D("arena: pico %zu MiB", a.high_water >> 20);
    arena_free(&a);
    db_close(&db);
    return 0;
}
