/* cmd_broker.inc — configurar lo que cobra tu broker.
 *
 * De este numero sale TODO el plan de compra: en cuantas cosas cabe repartir,
 * que ordenes compensan y cuales son tirar el dinero. Estaba fijo a 1 EUR, que
 * es lo que cobra un broker barato, y para quien pague 3 o 10 el plan entero
 * era erroneo sin decirlo. */

static int cmd_broker(const Options *o, int argc, char **argv)
{
    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("broker", e); return 1; }

    bool changed = false;
    for (int i = 0; i < argc; i++) {
        const char *k = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        /* Perfiles listos: la mayoria de la gente no sabe de memoria lo que le
         * cobra su broker, y equivocarse aqui estropea el plan entero. */
        if (strcmp(k, "--preset") == 0 && v) {
            if (strcmp(v, "revolut") == 0) {
                /* Revolut (Espana): 1 EUR por orden de accion suelta; los ETF
                 * con "plan de inversion" no pagan comision ni siquiera
                 * pasado el limite mensual; fracciones desde 1 EUR; sin
                 * comision de custodia. Comprobado en su web, septiembre 2026. */
                db_meta_set(&db, "broker_commission_cents", "100");
                db_meta_set(&db, "broker_fund_commission_cents", "0");
                db_meta_set(&db, "broker_fractional", "1");
                db_meta_set(&db, "broker_name", "Revolut");
            } else if (strcmp(v, "degiro") == 0) {
                db_meta_set(&db, "broker_commission_cents", "100");
                db_meta_set(&db, "broker_fund_commission_cents", "100");
                db_meta_set(&db, "broker_fractional", "0");
                db_meta_set(&db, "broker_name", "DEGIRO");
            } else if (strcmp(v, "generico") == 0) {
                db_meta_set(&db, "broker_commission_cents", "300");
                db_meta_set(&db, "broker_fund_commission_cents", "300");
                db_meta_set(&db, "broker_fractional", "0");
                db_meta_set(&db, "broker_name", "generico");
            } else {
                fprintf(stderr, "preset desconocido: %s (revolut|degiro|generico)\n", v);
                db_close(&db);
                return 2;
            }
            changed = true;
            i++;
        }
        else if (strcmp(k, "--fund-commission") == 0 && v) {
            bool ok;
            Cents c = parse_money(v, &ok);
            if (!ok || c < 0) { fprintf(stderr, "comision invalida\n"); db_close(&db); return 2; }
            char buf[32];
            snprintf(buf, sizeof buf, "%lld", (long long)c);
            db_meta_set(&db, "broker_fund_commission_cents", buf);
            changed = true;
            i++;
        }
        else if (strcmp(k, "--fractional") == 0 && v) {
            db_meta_set(&db, "broker_fractional",
                        (strcmp(v, "si") == 0 || strcmp(v, "1") == 0) ? "1" : "0");
            changed = true;
            i++;
        }
        else if (strcmp(k, "--commission") == 0 && v) {
            bool ok;
            Cents c = parse_money(v, &ok);
            if (!ok || c < 0) { fprintf(stderr, "comision invalida: %s\n", v); db_close(&db); return 2; }
            char buf[32];
            snprintf(buf, sizeof buf, "%lld", (long long)c);
            db_meta_set(&db, "broker_commission_cents", buf);
            changed = true;
            i++;
        } else if (strcmp(k, "--max-pct") == 0 && v) {
            double p = atof(v) / 100.0;
            if (!(p > 0.0001 && p < 0.5)) {
                fprintf(stderr, "porcentaje invalido: %s (esperaba algo entre 0.01 y 50)\n", v);
                db_close(&db);
                return 2;
            }
            char buf[32];
            snprintf(buf, sizeof buf, "%.6f", p);
            db_meta_set(&db, "broker_max_commission_pct", buf);
            changed = true;
            i++;
        }
    }

    char b1[48], b2[48], name[64] = "sin configurar";
    Cents comm = 100, fcomm = 100;
    double maxp = 0.01;
    bool frac = false;
    if (db_meta_get(&db, "broker_commission_cents", b1, sizeof b1) == OK)
        comm = (Cents)atoll(b1);
    fcomm = comm;
    if (db_meta_get(&db, "broker_fund_commission_cents", b1, sizeof b1) == OK)
        fcomm = (Cents)atoll(b1);
    if (db_meta_get(&db, "broker_max_commission_pct", b2, sizeof b2) == OK)
        maxp = atof(b2);
    if (db_meta_get(&db, "broker_fractional", b2, sizeof b2) == OK)
        frac = atoi(b2) != 0;
    db_meta_get(&db, "broker_name", name, sizeof name);

    /* Sin comision el limite ya no es el coste: se pone un suelo de 10 EUR
     * para que el plan no proponga ordenes de calderilla. */
    Cents min_stock = comm  > 0 ? (Cents)llround((double)comm  / maxp) : 1000;
    Cents min_fund  = fcomm > 0 ? (Cents)llround((double)fcomm / maxp) : 1000;

    puts("\n== TU BROKER ==============================================================\n");
    printf("  Broker                         %14s\n", name);
    printf("  Comision por accion suelta     %14s EUR\n", money_format(comm, b1, sizeof b1));
    printf("  Comision por fondo / ETF       %14s EUR%s\n",
           money_format(fcomm, b2, sizeof b2), fcomm == 0 ? "   <-- gratis" : "");
    printf("  Compra de fracciones           %14s\n", frac ? "SI" : "NO");
    printf("  Coste maximo aceptable         %13.2f%% del importe\n\n", maxp * 100.0);
    printf("  Orden minima sana en acciones  %14s EUR\n", money_format(min_stock, b1, sizeof b1));
    printf("  Orden minima sana en fondos    %14s EUR\n\n", money_format(min_fund, b2, sizeof b2));

    if (frac && fcomm == 0) {
        puts("  Con fracciones y fondos sin comision puedes invertir el importe EXACTO");
        puts("  que quieras en el fondo que quieras: el precio de la participacion deja");
        puts("  de ser una barrera y no hay comision que amortizar. Es la mejor");
        puts("  situacion posible para invertir cantidades pequenas.\n");
    } else if (!frac) {
        puts("  Sin fracciones hay que comprar titulos ENTEROS: un fondo a 167 EUR la");
        puts("  participacion no se puede comprar con 100 EUR, por bueno que sea.\n");
    }

    if (!changed) {
        puts("  Para cambiarlo:");
        puts("    invest broker --preset revolut     (acciones 1 EUR, ETF gratis, fracciones)");
        puts("    invest broker --preset degiro");
        puts("    invest broker --commission 3       (por accion suelta)");
        puts("    invest broker --fund-commission 0  (por fondo)");
        puts("    invest broker --fractional si\n");
    }

    db_close(&db);
    return 0;
}
