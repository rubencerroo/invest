/* cmd_portfolio.inc — comandos de cartera. Se incluye desde main.c para no
 * convertirlo en un fichero de mil líneas; la alternativa sería un cmd/ con
 * una tabla de despacho, y eso llegará cuando haya más comandos. */

static int cmd_tx(const Options *o, int argc, char **argv)
{
    if (argc < 1) {
        puts("Uso:\n"
             "  invest tx add <BUY|SELL|DIV|FEE|SPLIT|DEPOSIT|WITHDRAW> [opciones]\n"
             "      --ticker T --date YYYY-MM-DD --qty N --price P\n"
             "      [--fees F] [--tax T] [--ratio R] [--currency EUR] [--fx 1.0]\n"
             "      [--note \"texto\"]\n"
             "  invest tx list [--last N]\n"
             "  invest tx del <id>\n"
             "\n"
             "  En BUY/SELL, --price es el precio POR ACCION.\n"
             "  En DIV, --price es el importe BRUTO total y --tax la retencion.\n"
             "  En DEPOSIT/WITHDRAW, --price es el importe.\n"
             "  --fx convierte a divisa base: sin el, la plusvalia fiscal sale mal.");
        return 2;
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("tx", e); return 1; }

    int rc = 0;

    if (strcmp(argv[0], "list") == 0) {
        int last = 30;
        for (int i = 1; i + 1 < argc; i++)
            if (strcmp(argv[i], "--last") == 0) last = atoi(argv[i + 1]);
        rc = tx_list(&db, last);
    } else if (strcmp(argv[0], "del") == 0) {
        if (argc < 2) { fprintf(stderr, "tx del: falta el id\n"); rc = 2; }
        else {
            e = book_tx_delete(&db, atoll(argv[1]));
            if (e != OK) { print_err("tx del", e); rc = 1; }
            else LOG_I("operacion %s eliminada", argv[1]);
        }
    } else if (strcmp(argv[0], "add") == 0) {
        rc = tx_add(&db, argc - 1, argv + 1);
    } else {
        fprintf(stderr, "tx: subcomando desconocido '%s'\n", argv[0]);
        rc = 2;
    }

    db_close(&db);
    return rc;
}

static int cmd_portfolio(const Options *o, int argc, char **argv)
{
    bool risk = false;
    Date asof = 0;
    const char *bench = "SPY";
    char html_path[512] = "";

    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--html") == 0) {
            if (i + 1 < argc && argv[i + 1][0] != '-')
                snprintf(html_path, sizeof html_path, "%s", argv[++i]);
            else { mkdir_out(); snprintf(html_path, sizeof html_path, "informes/cartera.html"); }
        }
        else if (strcmp(argv[i], "risk") == 0) risk = true;
        else if (strcmp(argv[i], "--bench") == 0 && i + 1 < argc) bench = argv[++i];
        else if (strcmp(argv[i], "--asof") == 0 && i + 1 < argc) {
            if (date_parse(argv[++i], &asof) != OK) {
                fprintf(stderr, "fecha invalida: %s\n", argv[i]);
                return 2;
            }
        }
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("portfolio", e); return 1; }

    Arena a;
    if (arena_init(&a, 256u << 20, "portfolio") != OK) { db_close(&db); return 1; }

    Portfolio pf;
    e = book_build(&a, &db, asof, &pf);
    if (e != OK) { print_err("portfolio", e); arena_free(&a); db_close(&db); return 1; }

    pf_print_positions(&pf);
    if (risk) {
        e = pf_print_risk(&a, &db, &pf, bench);
        if (e != OK) print_err("riesgo", e);
    }

    if (html_path[0]) {
        if (report_portfolio_html(&a, &db, &pf, html_path) == OK)
            LOG_I("informe HTML: %s", html_path);
        else print_err("html", ERR_IO);
    }

    arena_free(&a);
    db_close(&db);
    return 0;
}

static int cmd_tax_report(const Options *o, int argc, char **argv)
{
    int year = date_year(date_today());
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--year") == 0 && i + 1 < argc) year = atoi(argv[++i]);
        else if (argv[i][0] != '-') year = atoi(argv[i]);
    }
    if (year < 1990 || year > 2100) { fprintf(stderr, "anio invalido\n"); return 2; }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("tax-report", e); return 1; }

    Arena a;
    if (arena_init(&a, 64u << 20, "tax") != OK) { db_close(&db); return 1; }

    TaxYear ty;
    e = book_tax_year(&a, &db, year, &ty);
    if (e != OK) { print_err("tax-report", e); arena_free(&a); db_close(&db); return 1; }

    pf_print_tax_year(&ty);

    arena_free(&a);
    db_close(&db);
    return 0;
}
