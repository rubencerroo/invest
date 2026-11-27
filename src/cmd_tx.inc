/* cmd_tx.inc — alta y listado de operaciones. */

static bool print_tx_count(const Tx *t, void *ud)
{
    (void)t;
    (*(int *)ud)++;
    return true;
}

typedef struct { int skip, left; } TxSkip;

static bool print_tx_skip(const Tx *t, void *ud)
{
    TxSkip *c = (TxSkip *)ud;
    if (c->skip > 0) { c->skip--; return true; }
    if (c->left <= 0) return false;
    c->left--;

    char d[12];
    printf("  %6lld  %-10s %-9s %-8s %10.4f %12.2f %8.2f %8.2f  %s\n",
           (long long)t->id, date_format(t->d, d, sizeof d),
           tx_kind_name(t->kind), t->ticker[0] ? t->ticker : "-",
           t->qty, (double)t->price / 100.0,
           (double)t->fees / 100.0, (double)t->tax / 100.0, t->note);
    return true;
}

static int tx_list(Db *db, int last)
{
    if (last <= 0) last = 30;

    /* Se cuentan primero para poder mostrar sólo las últimas sin cargar todo
     * en memoria: el recorrido va en orden ascendente. */
    int total = 0;
    book_tx_each(db, 0, print_tx_count, &total);

    int skip = total > last ? total - last : 0;
    printf("\n%d operaciones (mostrando las ultimas %d)\n",
           total, total - skip);
    printf("  %6s  %-10s %-9s %-8s %10s %12s %8s %8s  %s\n",
           "ID", "FECHA", "TIPO", "TICKER", "CANTIDAD", "PRECIO", "COMIS.", "RETEN.", "NOTA");

    TxSkip ctx = { skip, last };
    book_tx_each(db, 0, print_tx_skip, &ctx);
    return 0;
}

static int tx_add(Db *db, int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "tx add: falta el tipo de operacion\n"); return 2; }

    Tx t;
    memset(&t, 0, sizeof t);
    t.fx = 1.0;
    snprintf(t.currency, sizeof t.currency, "EUR");

    t.kind = tx_kind_parse(argv[0]);
    if (t.kind >= TX__COUNT) {
        fprintf(stderr, "tipo desconocido: %s (BUY SELL DIV FEE SPLIT DEPOSIT WITHDRAW)\n",
                argv[0]);
        return 2;
    }

    const char *ticker = NULL;
    bool ok = true;
    for (int i = 1; i < argc; i++) {
        const char *k = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (!v) break;
        if      (strcmp(k, "--ticker") == 0)   { ticker = v; i++; }
        else if (strcmp(k, "--date") == 0)     { if (date_parse(v, &t.d) != OK) ok = false; i++; }
        else if (strcmp(k, "--qty") == 0)      { t.qty = atof(v); i++; }
        else if (strcmp(k, "--price") == 0)    { t.price = parse_money(v, &ok); i++; }
        else if (strcmp(k, "--fees") == 0)     { t.fees = parse_money(v, &ok); i++; }
        else if (strcmp(k, "--tax") == 0)      { t.tax = parse_money(v, &ok); i++; }
        else if (strcmp(k, "--ratio") == 0)    { t.ratio = atof(v); i++; }
        else if (strcmp(k, "--fx") == 0)       { t.fx = atof(v); i++; }
        else if (strcmp(k, "--currency") == 0) { snprintf(t.currency, sizeof t.currency, "%s", v); i++; }
        else if (strcmp(k, "--note") == 0)     { snprintf(t.note, sizeof t.note, "%s", v); i++; }
        if (!ok) { fprintf(stderr, "valor invalido en %s\n", k); return 2; }
    }

    if (t.d == DATE_INVALID) t.d = date_today();

    if (ticker) {
        Err e = db_instrument_id(db, ticker, &t.instrument_id);
        if (e != OK) {
            fprintf(stderr, "ticker desconocido: %s\n", ticker);
            fprintf(stderr, "Ejecuta antes 'invest fetch %s' para darlo de alta.\n", ticker);
            return 1;
        }
        snprintf(t.ticker, sizeof t.ticker, "%s", ticker);
    }

    /* Comprobaciones que evitan operaciones sin sentido en la base. */
    if ((t.kind == TX_BUY || t.kind == TX_SELL) && t.qty <= 0) {
        fprintf(stderr, "%s requiere --qty > 0\n", tx_kind_name(t.kind));
        return 2;
    }
    if ((t.kind == TX_BUY || t.kind == TX_SELL) && t.price <= 0) {
        fprintf(stderr, "%s requiere --price > 0\n", tx_kind_name(t.kind));
        return 2;
    }
    if (t.kind == TX_SPLIT && t.ratio <= 0) {
        fprintf(stderr, "SPLIT requiere --ratio (2 = un 2x1)\n");
        return 2;
    }

    Err e = book_tx_add(db, &t);
    if (e != OK) { print_err("tx add", e); return 1; }

    char d[12];
    LOG_I("registrada: %s %s %.4f @ %.2f el %s",
          tx_kind_name(t.kind), t.ticker[0] ? t.ticker : "-",
          t.qty, (double)t.price / 100.0, date_format(t.d, d, sizeof d));
    return 0;
}
