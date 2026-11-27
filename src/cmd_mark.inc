/* cmd_mark.inc — registra fondos cotizados con su coste y su papel.
 *
 * Un ETF no tiene cuentas que analizar. Sin esta marca el universo los
 * rechazaba por "sin fundamentales", que es cierto pero suena a dato que falta
 * cuando en realidad es un dato que no existe ni existira. La diferencia
 * importa: lo primero se arregla descargando, lo segundo no.
 *
 * Lee `universo/etf.txt` con su formato completo:
 *     TICKER | coste anual en % | papel | descripcion */

static int cmd_mark_etf(const Options *o, int argc, char **argv)
{
    const char *path = NULL;
    for (int i = 0; i < argc; i++)
        if (strcmp(argv[i], "--file") == 0 && i + 1 < argc) { path = argv[i + 1]; break; }

    if (!path && argc < 1) {
        fprintf(stderr, "mark-etf: usa --file universo/etf.txt, o pasa tickers sueltos\n");
        return 2;
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("mark-etf", e); return 1; }

    int marked = 0, missing = 0;
    db_begin(&db);

    if (path) {
        FILE *f = fopen(path, "rb");
        if (!f) {
            LOG_E("no se puede abrir %s", path);
            db_rollback(&db);
            db_close(&db);
            return 1;
        }
        char line[512];
        while (fgets(line, sizeof line, f)) {
            char *hash = strchr(line, '#');
            if (hash) *hash = '\0';

            /* Troceo por barras: ticker | coste | papel | descripcion. */
            char *field[6] = { NULL, NULL, NULL, NULL, NULL, NULL };
            int nf = 0;
            char *p = line;
            while (nf < 6) {
                field[nf++] = p;
                char *bar = strchr(p, '|');
                if (!bar) break;
                *bar = '\0';
                p = bar + 1;
            }
            for (int i = 0; i < nf; i++) {
                char *s = field[i];
                while (*s == ' ' || *s == '\t') s++;
                char *end = s + strlen(s);
                while (end > s && (end[-1] == '\n' || end[-1] == '\r' ||
                                   end[-1] == ' '  || end[-1] == '\t')) *--end = '\0';
                field[i] = s;
            }
            if (!field[0] || !field[0][0]) continue;

            int64_t id = 0;
            if (db_instrument_id(&db, field[0], &id) != OK) {
                LOG_W("%s no esta en la base: descarga antes sus precios", field[0]);
                missing++;
                continue;
            }
            /* El coste va en el fichero en %, y se guarda en tanto por uno. */
            double er = (nf > 1 && field[1][0]) ? atof(field[1]) / 100.0 : NA;
            const char *role = (nf > 2 && field[2][0]) ? field[2] : NULL;
            const char *desc = (nf > 3 && field[3][0]) ? field[3] : NULL;
            const char *dom  = (nf > 4 && field[4][0]) ? field[4] : NULL;
            const char *cov  = (nf > 5 && field[5][0]) ? field[5] : NULL;
            if (db_instrument_set_fund(&db, field[0], er, role, desc, dom, cov) == OK)
                marked++;
        }
        fclose(f);
    } else {
        for (int i = 0; i < argc; i++) {
            if (argv[i][0] == '-') continue;
            int64_t id = 0;
            if (db_instrument_id(&db, argv[i], &id) != OK) { missing++; continue; }
            if (db_instrument_set_kind(&db, argv[i], "etf") == OK) marked++;
        }
    }

    db_commit(&db);
    printf("Marcados %d fondos", marked);
    if (missing) printf("; %d no estaban en la base", missing);
    puts(".");
    db_close(&db);
    return 0;
}
