#include "plan.h"
#include "../analytics/cov.h"
#include "../analytics/risk.h"
#include "../analytics/stats.h"
#include "../core/log.h"
#include "../core/money.h"

#include <math.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Comisión por orden del broker. Es el número del que sale TODO el plan: en
 * cuántas cosas cabe repartir, qué órdenes compensan y cuáles no.
 *
 * Estaba fijo a 1 EUR y eso invalidaba el plan entero para quien pague otra
 * cosa. Ahora se guarda en la base (`invest broker --commission 3`) y el valor
 * de aquí es solo el de partida, el de un broker barato en Espana
 * (DEGIRO, IBKR, MyInvestor). */
#define PLAN_DEFAULT_COMMISSION  100     /* 1,00 EUR por orden */
#define PLAN_DEFAULT_MAX_PCT     0.01    /* que no se lleve mas del 1% */

static Cents  g_commission = PLAN_DEFAULT_COMMISSION;   /* acciones sueltas */
static Cents  g_fund_commission = PLAN_DEFAULT_COMMISSION; /* fondos */
static double g_max_pct    = PLAN_DEFAULT_MAX_PCT;
static bool   g_fractional = false;   /* ¿deja comprar fracciones de titulo? */

/* Suelo para una orden de fondo cuando no cuesta comision: sin el, el plan
 * partiria 100 EUR en veinte ordenes de cinco, que no hace dano pero tampoco
 * sirve de nada y convierte la cartera en algo imposible de seguir. */
#define PLAN_DUST_FLOOR  1000   /* 10,00 EUR */

/* Lee la configuración del broker. Si no se ha configurado, los de partida. */
static void load_broker(Db *db)
{
    g_commission = PLAN_DEFAULT_COMMISSION;
    g_max_pct    = PLAN_DEFAULT_MAX_PCT;
    if (!db) return;
    char buf[48];
    if (db_meta_get(db, "broker_commission_cents", buf, sizeof buf) == OK) {
        long long v = atoll(buf);
        if (v >= 0 && v < 10000000) g_commission = (Cents)v;
    }
    if (db_meta_get(db, "broker_max_commission_pct", buf, sizeof buf) == OK) {
        double v = atof(buf);
        if (v > 0.0001 && v < 0.5) g_max_pct = v;
    }
    /* Comision de los FONDOS aparte: hay brokers (Revolut con sus planes de
     * inversion) que cobran por accion suelta pero no por ETF. La diferencia
     * cambia el plan entero, no un decimal. */
    g_fund_commission = g_commission;
    if (db_meta_get(db, "broker_fund_commission_cents", buf, sizeof buf) == OK) {
        long long v = atoll(buf);
        if (v >= 0 && v < 10000000) g_fund_commission = (Cents)v;
    }
    g_fractional = false;
    if (db_meta_get(db, "broker_fractional", buf, sizeof buf) == OK)
        g_fractional = atoi(buf) != 0;
}

static void add_note(PurchasePlan *p, const char *fmt, ...)
{
    if (p->n_notes >= 6) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->notes[p->n_notes], sizeof p->notes[0], fmt, ap);
    va_end(ap);
    p->n_notes++;
}

static void add_later(PurchasePlan *p, const char *ticker, const char *name,
                      Cents needed, const char *why)
{
    if (p->n_later >= PLAN_MAX_LATER) return;
    PlanLater *l = &p->later[p->n_later++];
    snprintf(l->ticker, sizeof l->ticker, "%s", ticker);
    snprintf(l->name, sizeof l->name, "%s", name);
    snprintf(l->why, sizeof l->why, "%s", why);
    l->needed = needed;
}

/* Dónde cotiza, deducido del sufijo del ticker. El usuario tiene que poder
 * buscarlo en su broker, y "AAPL" a secas no le dice en qué mercado mirar. */
static void market_of(const char *ticker, char *out, size_t n, char *cur, size_t nc)
{
    const char *dot = strrchr(ticker, '.');
    const char *m = "Estados Unidos (NYSE/Nasdaq)";
    const char *c = "USD";
    if (dot) {
        if      (strcmp(dot, ".DE") == 0) { m = "Xetra (Alemania)";      c = "EUR"; }
        else if (strcmp(dot, ".AS") == 0) { m = "Euronext Amsterdam";    c = "EUR"; }
        else if (strcmp(dot, ".MI") == 0) { m = "Borsa Italiana (Milan)"; c = "EUR"; }
        else if (strcmp(dot, ".PA") == 0) { m = "Euronext Paris";        c = "EUR"; }
        else if (strcmp(dot, ".MC") == 0) { m = "Bolsa de Madrid";       c = "EUR"; }
        else if (strcmp(dot, ".L")  == 0) { m = "London Stock Exchange"; c = "GBP"; }
        else if (strcmp(dot, ".SW") == 0) { m = "SIX (Suiza)";           c = "CHF"; }
        else                              { m = "mercado extranjero";    c = "";    }
    }
    snprintf(out, n, "%s", m);
    snprintf(cur, nc, "%s", c);
}

static Cents commission_for(bool is_fund)
{
    return is_fund ? g_fund_commission : g_commission;
}

/* Orden minima sana para cada tipo: la que hace que la comision no pase del
 * maximo aceptable. Si no hay comision, el limite lo pone el sentido comun. */
static Cents min_order_for(bool is_fund)
{
    Cents c = commission_for(is_fund);
    if (c <= 0) return PLAN_DUST_FLOOR;
    Cents m = (Cents)llround((double)c / g_max_pct);
    return m < PLAN_DUST_FLOOR ? PLAN_DUST_FLOOR : m;
}

/* FAMILIA del fondo: qué papel cubre, no qué índice replica.
 *
 * Un S&P 500, un MSCI World y un ACWI IMI son SUSTITUTOS, no complementos:
 * los tres son "bolsa mundial de empresas grandes" con distinto recorte. Tener
 * los tres no diversifica nada, solo triplica el papeleo. El filtro anterior
 * comparaba la cobertura exacta y por eso los dejaba pasar a los tres.
 *
 * Solo entra UN fondo por familia. Y si el elegido ya incluye emergentes
 * (cobertura "mundo"), tampoco tiene sentido anadir un fondo de emergentes
 * aparte: ya los tienes dentro. */
static const char *fund_family(const char *coverage)
{
    if (strcmp(coverage, "mundo") == 0 || strcmp(coverage, "desarrollados") == 0 ||
        strcmp(coverage, "eeuu") == 0  || strcmp(coverage, "exeeuu") == 0)
        return "bolsa";
    if (strcmp(coverage, "emergentes") == 0) return "emergentes";
    if (coverage[0] == 0) return "";
    return coverage;
}

/* Que compra el fondo, en una frase que se entienda sin saber que es un indice. */
static const char *coverage_text(const char *cov)
{
    if (strcmp(cov, "mundo") == 0)
        return "practicamente todas las empresas cotizadas del mundo (unas 9.000, "
               "incluidos paises emergentes)";
    if (strcmp(cov, "desarrollados") == 0)
        return "unas 1.400 empresas de los 23 paises desarrollados";
    if (strcmp(cov, "eeuu") == 0)
        return "las 500 mayores empresas de Estados Unidos, y solo de ese pais";
    if (strcmp(cov, "emergentes") == 0)
        return "empresas de paises emergentes";
    if (strcmp(cov, "exeeuu") == 0)
        return "empresas de todo el mundo excepto Estados Unidos";
    return "un conjunto amplio de empresas";
}

/* --------------------------------------------- solapamiento con la cartera ---
 *
 * La pregunta que faltaba: lo que te propongo comprar, ¿se parece a lo que YA
 * tienes? Recomendarle un fondo de mineras a quien ya tiene el 100% en mineras
 * de cobre es "diversificar" sobre el papel y no diversificar nada.
 *
 * Se mide con la correlación entre la rentabilidad diaria del candidato y la
 * de la cartera actual, sobre los dos últimos años. Es el tipo de cálculo que
 * el usuario no puede hacer de cabeza y para el que tiene sentido un programa.
 *
 * Correlación NO es solapamiento exacto: dos fondos distintos pueden moverse
 * igual por razones de mercado. Pero como aviso funciona, y es honesto decir
 * en qué se basa. */
static Err portfolio_returns(Arena *a, Db *db, const HoldingsReview *hr,
                             RetSeries *out, bool *ok)
{
    *ok = false;
    if (!hr || hr->n == 0) return OK;

    /* Con una sola posición, la serie de la cartera ES la de esa posición. */
    size_t best = 0;
    double bestw = -1;
    for (size_t i = 0; i < hr->n; i++)
        if (hr->item[i].weight > bestw) { bestw = hr->item[i].weight; best = i; }

    int64_t id = 0;
    if (db_instrument_id(db, hr->item[best].ticker, &id) != OK) return OK;
    Bar *bars = NULL;
    size_t nb = 0;
    if (db_price_load(db, a, id, 0, 0, &bars, &nb) != OK || nb < 120) return OK;
    if (ret_build(a, bars, nb, out, NULL) != OK) return OK;
    *ok = true;
    return OK;
}

/* Correlación entre dos series, alineando por fecha y usando como mucho los
 * dos últimos años de fechas comunes. */
static double correlation_with(Arena *a, Db *db, const char *ticker,
                               const RetSeries *port)
{
    int64_t id = 0;
    if (db_instrument_id(db, ticker, &id) != OK) return NA;
    size_t mark = arena_mark(a);
    Bar *bars = NULL;
    size_t nb = 0;
    double out = NA;
    if (db_price_load(db, a, id, 0, 0, &bars, &nb) == OK && nb >= 120) {
        RetSeries c;
        if (ret_build(a, bars, nb, &c, NULL) == OK) {
            /* Recorrido simultáneo: las dos series están ordenadas por fecha. */
            double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
            size_t n = 0;
            size_t i = c.n, j = port->n;
            while (i > 0 && j > 0 && n < 504) {
                if (c.d[i - 1] == port->d[j - 1]) {
                    double x = c.r[i - 1], y = port->r[j - 1];
                    sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;
                    n++; i--; j--;
                } else if (c.d[i - 1] > port->d[j - 1]) i--;
                else j--;
            }
            if (n >= 60) {
                double cov = sxy / (double)n - (sx / (double)n) * (sy / (double)n);
                double vx = sxx / (double)n - (sx / (double)n) * (sx / (double)n);
                double vy = syy / (double)n - (sy / (double)n) * (sy / (double)n);
                if (vx > 0 && vy > 0) out = cov / sqrt(vx * vy);
            }
        }
    }
    arena_release(a, mark);
    return out;
}

/* Orden de preferencia entre fondos amplios. MENOR es mejor.
 *
 * LA AMPLITUD MANDA SOBRE EL COSTE, y esto corrige un error de criterio real:
 * el plan elegia por coste a secas y acababa recomendando meter los 100 EUR
 * enteros en un S&P 500, es decir, en 500 empresas de un solo pais, porque
 * costaba un 0,03% en vez de un 0,17%. Esa diferencia son 14 EUR al anio por
 * cada 10.000; la diferencia entre un pais y el mundo entero no se mide en
 * euros al anio, se mide en el riesgo de que a ese pais le vaya mal una
 * decada. Optimizar el decimal y equivocarse en lo gordo.
 *
 * El coste sigue contando, pero como desempate. */
static int fund_rank(const CoreFund *f)
{
    int breadth = 4;
    if      (strcmp(f->coverage, "mundo") == 0)         breadth = 0;
    else if (strcmp(f->coverage, "desarrollados") == 0) breadth = 1;
    else if (strcmp(f->coverage, "exeeuu") == 0)        breadth = 2;
    else if (strcmp(f->coverage, "eeuu") == 0)          breadth = 3;
    else if (strcmp(f->coverage, "emergentes") == 0)    breadth = 5;

    int cost = IS_NA(f->expense_ratio) ? 50 : (int)(f->expense_ratio * 10000.0);
    if (cost > 49) cost = 49;
    return breadth * 100 + cost;
}

/* Añade una orden si cabe y si la comisión no se la come. Devuelve lo gastado. */
static Cents try_order(PurchasePlan *p, const char *ticker, const char *name,
                       Cents price, Cents budget, bool is_fund, const char *why)
{
    if (p->n_orders >= PLAN_MAX_ORDERS) return 0;
    if (price <= 0) return 0;

    Cents comm = commission_for(is_fund);
    if (budget <= comm) return 0;

    /* Con fracciones se compra el importe EXACTO; sin ellas, titulos enteros y
     * lo que sobre se queda fuera. La diferencia es enorme con poco dinero: un
     * fondo a 167 EUR la participacion es inalcanzable con 100 EUR si hay que
     * comprar entero, y perfectamente comprable si se admiten fracciones. */
    double q;
    Cents amount;
    if (g_fractional) {
        amount = budget - comm;
        if (amount < PLAN_DUST_FLOOR) return 0;
        q = (double)amount / (double)price;
    } else {
        q = floor((double)(budget - comm) / (double)price);
        if (q < 1) return 0;
        amount = (Cents)llround(q * (double)price);
    }
    double comm_pct = amount > 0 ? (double)comm / (double)amount : 0.0;
    /* La regla que faltaba comprobar: si la comision se lleva mas del maximo
     * aceptable, la orden no se hace. Sin esto el plan colaba acciones de 16
     * EUR con 1 EUR de comision, o sea un 6%: justo lo que el sistema dice
     * evitar, propuesto por el propio sistema. */
    if (comm_pct > g_max_pct) return 0;

    PlanOrder *o = &p->order[p->n_orders];
    memset(o, 0, sizeof *o);
    snprintf(o->ticker, sizeof o->ticker, "%s", ticker);
    snprintf(o->name, sizeof o->name, "%s", name);
    market_of(ticker, o->market, sizeof o->market, o->currency, sizeof o->currency);
    o->is_fund = is_fund;
    o->qty = q;
    o->price = price;
    o->amount = amount;
    o->commission = comm;
    o->total = amount + comm;
    o->commission_pct = comm_pct;
    o->order = p->n_orders + 1;
    snprintf(o->why, sizeof o->why, "%s", why);
    p->n_orders++;
    return o->total;
}

Err plan_build(Arena *a, Db *db, const AdviceReport *ar, const HoldingsReview *hr,
               Cents cash, PurchasePlan *out)
{
    (void)a;
    memset(out, 0, sizeof *out);
    load_broker(db);
    out->cash = cash;
    out->commission_flat = g_commission;
    out->max_commission_pct = g_max_pct;

    /* Orden mínima sana: aquella en la que la comisión no pasa del 1%. Con 1 €
     * de comisión son 100 €. Es la cifra de la que sale todo lo demás. */
    /* El plan se dimensiona con la orden minima del instrumento MAS BARATO de
     * operar: si los fondos son gratis, no tiene sentido exigir 100 EUR. */
    out->min_order = min_order_for(true);
    if (min_order_for(false) < out->min_order) out->min_order = min_order_for(false);

    if (cash <= 0) {
        snprintf(out->headline, sizeof out->headline,
                 "No has dicho cuanto dinero tienes, asi que no hay plan de compra. "
                 "Escribe una cantidad y te digo exactamente que comprar con ella.");
        return OK;
    }

    out->viable_positions = (int)(cash / out->min_order);
    if (out->viable_positions < 1) out->viable_positions = 1;
    /* Sin comision el limite deja de ser el coste y pasa a ser que la cartera
     * siga siendo seguible: repartir 100 EUR en veinte cosas no cuesta dinero,
     * pero no aporta nada y no hay quien lo revise. */
    if (commission_for(true) == 0 && out->viable_positions > 6)
        out->viable_positions = 6;
    if (out->viable_positions > PLAN_MAX_ORDERS) out->viable_positions = PLAN_MAX_ORDERS;

    /* --- Construir la lista de candidatos por prioridad ---
     *
     * Primero el núcleo, porque es la decisión que más pesa y la que menos
     * depende de acertar. Después las acciones por convicción. */
    typedef struct {
        const char *ticker, *name;
        Cents price;
        bool is_fund;
        double corr;
        char coverage[16];
        char why[300];
    } Cand;
    Cand cand[64];
    int nc = 0;
    char b0[48];

    /* La serie de la cartera actual, para medir el solapamiento. */
    RetSeries port;
    bool have_port = false;
    portfolio_returns(a, db, hr, &port, &have_port);

    /* 1. El nucleo recomendado, si cabe. */
    if (ar && ar->has_core) {
        for (size_t i = 0; i < ar->core.n && nc < 64; i++) {
            const CoreFund *f = &ar->core.fund[i];
            if (!f->recommended || f->price <= 0) continue;
            cand[nc].ticker = f->ticker;
            cand[nc].name = f->name;
            cand[nc].price = f->price;
            cand[nc].is_fund = true;
            cand[nc].corr = NA;
            snprintf(cand[nc].coverage, sizeof cand[nc].coverage, "%s", f->coverage);
            snprintf(cand[nc].why, sizeof cand[nc].why,
                     "El nucleo. Compra el mercado entero de golpe al %.2f%% anual, asi "
                     "que no dependes de acertar con ninguna empresa. Es lo primero "
                     "porque es lo que menos puede salir mal.",
                     IS_NA(f->expense_ratio) ? 0.0 : f->expense_ratio * 100.0);
            nc++;
        }

        /* 2. Los DEMAS fondos amplios que se puedan comprar, ordenados por
         *    coste. Existen aqui por un motivo muy concreto: el nucleo elegido
         *    puede costar 717 EUR la participacion, y con 100 EUR no se puede
         *    comprar por muy bueno que sea. Antes el plan se saltaba todos los
         *    fondos y acababa proponiendo una accion suelta estadounidense,
         *    que con ese dinero es una loteria y ademas paga cambio de divisa.
         *    Un fondo equivalente con la participacion a 16 EUR hace el mismo
         *    trabajo y si cabe. */
        for (int pass = 0; pass < 2; pass++) {
            const char *want = pass == 0 ? "nucleo" : "global";
            for (;;) {
                const CoreFund *best = NULL;
                for (size_t i = 0; i < ar->core.n; i++) {
                    const CoreFund *f = &ar->core.fund[i];
                    if (f->recommended || f->price <= 0) continue;
                    if (strcmp(f->role, want) != 0) continue;
                    if (f->domicile[0] == 'U' && f->domicile[1] == 'S') continue;
                    if (IS_NA(f->expense_ratio)) continue;
                    bool seen = false;
                    for (int j = 0; j < nc; j++)
                        if (strcmp(cand[j].ticker, f->ticker) == 0) seen = true;
                    if (seen) continue;
                    if (!best || fund_rank(f) < fund_rank(best)) best = f;
                }
                if (!best || nc >= 64) break;
                cand[nc].ticker = best->ticker;
                cand[nc].name = best->name;
                cand[nc].price = best->price;
                cand[nc].is_fund = true;
                cand[nc].corr = NA;
                snprintf(cand[nc].coverage, sizeof cand[nc].coverage, "%s", best->coverage);
                snprintf(cand[nc].why, sizeof cand[nc].why,
                         "Compra %s en un solo producto, al %.2f%% anual. %sSu "
                         "participacion cuesta poco, asi que cabe en este presupuesto.",
                         coverage_text(best->coverage), best->expense_ratio * 100.0,
                         best->years < 10
                           ? "Ojo: lleva pocos anios cotizando, aunque el indice que "
                             "replica es antiguo. "
                           : "");
                nc++;
            }
        }
    }

    /* 3. Acciones sueltas, SOLO si el dinero da para repartir de verdad.
     *
     * Con dinero para una o dos posiciones, una accion suelta no es una
     * cartera: es una apuesta a una empresa concreta, y ademas en dolares, con
     * su cambio de divisa. El sistema no lo propone, y lo dice. */
    if (ar && out->viable_positions >= 3) {
        for (size_t i = 0; i < ar->n && nc < 64; i++) {
            const Advice *ad = &ar->item[i];
            if (ad->kind != ADV_BUY && ad->kind != ADV_ADD) continue;
            if (ad->price <= 0) continue;
            cand[nc].ticker = ad->ticker;
            cand[nc].name = ad->name;
            cand[nc].price = ad->price;
            cand[nc].is_fund = false;
            /* El motivo principal y la pega principal, recortados para que
             * quepan los dos: media razon de cada lado vale mas que una
             * entera de un solo lado. */
            /* La primera pega que NO hable de la comision: esa ya la resuelve
             * este plan, y repetirla aqui solo confunde. */
            const char *con = NULL;
            for (int j = 0; j < ad->n_cons; j++) {
                if (strstr(ad->cons[j], "comision")) continue;
                con = ad->cons[j];
                break;
            }
            snprintf(cand[nc].why, sizeof cand[nc].why, "%.140s%s%.140s",
                     ad->n_pros > 0 ? ad->pros[0] : ad->headline,
                     con ? "  Pero ojo: " : "", con ? con : "");
            nc++;
        }
    } else if (ar) {
        add_note(out, "Con este dinero no se proponen acciones sueltas, solo fondos. "
                      "Una sola accion no es una cartera: es una apuesta a una empresa "
                      "concreta, y encima en dolares, con su cambio de divisa. Hacen "
                      "falta unos %s EUR para empezar a repartir entre acciones.",
                 money_format(out->min_order * 3, b0, sizeof b0));
    }

    if (nc == 0) {
        snprintf(out->headline, sizeof out->headline,
                 "No hay ninguna idea de compra con los datos cargados.");
        return OK;
    }

    /* Solapamiento de cada candidato con lo que ya tiene. */
    if (have_port) {
        for (int i = 0; i < nc; i++) {
            cand[i].corr = correlation_with(a, db, cand[i].ticker, &port);
            if (IS_NA(cand[i].corr)) continue;
            size_t len = strlen(cand[i].why);
            if (len + 120 >= sizeof cand[i].why) continue;
            if (cand[i].corr > 0.80)
                snprintf(cand[i].why + len, sizeof cand[i].why - len,
                         "  OJO: se mueve casi igual que lo que ya tienes "
                         "(correlacion %.2f): comprarlo diversifica poco.", cand[i].corr);
            else if (cand[i].corr < 0.40)
                snprintf(cand[i].why + len, sizeof cand[i].why - len,
                         "  Se mueve distinto a lo que ya tienes (correlacion %.2f), que "
                         "es justo lo que se busca al diversificar.", cand[i].corr);
        }
    }

    /* --- Repartir el dinero ---
     *
     * A cada posición viable le toca una parte igual. No se usan los pesos del
     * optimizador aquí a propósito: con poco dinero, la diferencia entre un 8%
     * y un 12% objetivo es ruido frente al efecto de la comisión, y partes
     * iguales es lo único que el usuario puede comprobar de cabeza. */
    Cents per_slot = cash / out->viable_positions;
    Cents left = cash;

    for (int i = 0; i < nc && out->n_orders < out->viable_positions; i++) {
        Cents budget = per_slot < left ? per_slot : left;
        /* A la última orden le va todo lo que queda: dejar 40 € muertos por
         * repartir en partes exactas sería tonto. */
        if (out->n_orders == out->viable_positions - 1) budget = left;

        /* Una sola cosa por familia. */
        const char *fam = fund_family(cand[i].coverage);
        bool duplicate = false;
        if (fam[0]) {
            for (int j = 0; j < out->n_orders; j++) {
                const char *fj = fund_family(out->order[j].coverage);
                if (fj[0] && strcmp(fj, fam) == 0) duplicate = true;
                /* Un fondo "mundo" ya lleva emergentes dentro. */
                if (strcmp(fam, "emergentes") == 0 &&
                    strcmp(out->order[j].coverage, "mundo") == 0) duplicate = true;
            }
        }
        if (duplicate) {
            add_later(out, cand[i].ticker, cand[i].name, 0,
                      "Compra practicamente lo mismo que un fondo que ya entra en el "
                      "plan. Tener los dos no diversifica: duplica.");
            continue;
        }

        Cents spent = try_order(out, cand[i].ticker, cand[i].name, cand[i].price,
                                budget, cand[i].is_fund, cand[i].why);
        if (spent > 0) {
            out->order[out->n_orders - 1].corr_portfolio = cand[i].corr;
            snprintf(out->order[out->n_orders - 1].coverage,
                     sizeof out->order[0].coverage, "%s", cand[i].coverage);
            left -= spent;
            out->spent += spent;
        } else {
            char why[240], b1[48], b2[48];
            if (cand[i].price > budget)
                snprintf(why, sizeof why,
                         "Un solo titulo cuesta %s EUR y en su parte del reparto caben "
                         "%s EUR: no llega ni para uno.",
                         money_format(cand[i].price, b1, sizeof b1),
                         money_format(budget, b2, sizeof b2));
            else
                snprintf(why, sizeof why,
                         "Con este dinero su orden seria tan pequena que la comision se "
                         "llevaria mas del %.0f%%.", g_max_pct * 100.0);
            add_later(out, cand[i].ticker, cand[i].name,
                      cand[i].price > budget ? cand[i].price + commission_for(cand[i].is_fund)
                                             : min_order_for(cand[i].is_fund), why);
        }
    }

    /* Los que no han entrado porque ya no quedaban huecos. */
    for (int i = 0; i < nc && out->n_later < PLAN_MAX_LATER; i++) {
        bool already = false;
        for (int j = 0; j < out->n_orders; j++)
            if (strcmp(out->order[j].ticker, cand[i].ticker) == 0) already = true;
        for (int j = 0; j < out->n_later; j++)
            if (strcmp(out->later[j].ticker, cand[i].ticker) == 0) already = true;
        if (already) continue;
        add_later(out, cand[i].ticker, cand[i].name, out->min_order,
                  "Buena idea, pero hoy no hay dinero para tantas cosas. Va en la "
                  "siguiente aportacion.");
    }

    /* Segunda pasada: repartir lo que ha sobrado.
     *
     * Comprar titulos ENTEROS deja calderilla en cada orden, y con ocho ordenes
     * eso sumaba casi 300 EUR sin invertir de cada 1.000. Anadir titulos a una
     * orden que YA existe no cuesta otra comision, asi que es dinero que entra
     * gratis. Se reparte por orden de prioridad y se repite mientras quepa. */
    if (g_fractional && out->n_orders > 0 && left > 0) {
        /* Con fracciones no hay calderilla que justificar: lo que queda entra
         * entero en la primera orden. */
        PlanOrder *o = &out->order[0];
        if (o->price > 0) {
            o->amount += left;
            o->total += left;
            o->qty = (double)o->amount / (double)o->price;
            out->spent += left;
            left = 0;
        }
    } else {
        for (bool progress = true; progress && left > 0; ) {
            progress = false;
            for (int i = 0; i < out->n_orders && left > 0; i++) {
                PlanOrder *o = &out->order[i];
                if (o->price <= 0 || o->price > left) continue;
                o->qty += 1;
                o->amount += o->price;
                o->total += o->price;
                left -= o->price;
                out->spent += o->price;
                progress = true;
            }
        }
    }
    for (int i = 0; i < out->n_orders; i++) {
        PlanOrder *o = &out->order[i];
        if (o->amount > 0) o->commission_pct = (double)o->commission / (double)o->amount;
    }

    for (int i = 0; i < out->n_orders; i++) {
        out->commission_total += out->order[i].commission;
        out->order[i].weight_of_plan = cash > 0
            ? (double)out->order[i].total / (double)cash : 0.0;
    }
    out->leftover = left;

    /* --- El titular y el "cuándo" --- */
    char b1[48], b2[48], b3[48];
    if (out->n_orders == 0) {
        snprintf(out->headline, sizeof out->headline,
                 "Con %s EUR no se puede comprar nada sin que la comision se lleve una "
                 "parte indecente. El titulo mas barato de la lista cuesta mas que eso, "
                 "o la orden no llegaria al minimo sano de %s EUR.",
                 money_format(cash, b1, sizeof b1),
                 money_format(out->min_order, b2, sizeof b2));
    } else if (out->n_orders == 1) {
        /* El motivo de que sea UNA sola compra cambia segun el broker: con
         * comision es que repartir multiplica costes; sin comision es que el
         * fondo elegido ya lleva dentro todo lo demas. Decir lo que no toca
         * seria dar una razon falsa. */
        snprintf(out->headline, sizeof out->headline,
                 "Con %s EUR la respuesta es UNA sola compra: %s por %s EUR. %s",
                 money_format(cash, b1, sizeof b1), out->order[0].ticker,
                 money_format(out->order[0].total, b2, sizeof b2),
                 commission_for(out->order[0].is_fund) == 0
                   ? "No porque no quepa mas, sino porque ese fondo ya compra miles de "
                     "empresas de todo el mundo: anadir otro fondo parecido no "
                     "diversifica nada, solo da mas cosas que vigilar."
                   : "Repartir esta cantidad entre varias cosas no diversifica, solo "
                     "multiplica comisiones.");
    } else {
        char b4[48];
        snprintf(out->headline, sizeof out->headline,
                 "Con %s EUR caben %d compras. Salen %s EUR de tu cuenta, de los cuales "
                 "%s EUR son comisiones, y te sobran %s EUR.",
                 money_format(cash, b1, sizeof b1), out->n_orders,
                 money_format(out->spent, b2, sizeof b2),
                 money_format(out->commission_total, b3, sizeof b3),
                 money_format(out->leftover, b4, sizeof b4));
    }

    snprintf(out->when, sizeof out->when,
             "CUANDO: hoy mismo, en cualquier momento con el mercado abierto. No hay "
             "ningun momento mejor que otro para una compra a largo plazo, y esperar al "
             "\"momento bueno\" cuesta mas dinero del que ahorra. Xetra y Milan abren de "
             "9:00 a 17:30, Nueva York de 15:30 a 22:00 (hora peninsular).\n\n"
             "COMO: orden LIMITADA al precio que ves o un poco por encima, nunca a "
             "mercado. Con un ETF poco negociado, una orden a mercado te puede ejecutar "
             "varios centimos peor, y en importes pequenos eso pesa mas que la comision.\n\n"
             "DESPUES: %s",
             out->n_later > 0
               ? "cuando vuelvas a tener dinero, sigue por la lista de abajo en ese "
                 "orden. Aportar cada mes o cada trimestre a lo mismo es mas barato y "
                 "mas eficaz que buscar la idea perfecta."
               : "repite la aportacion cuando tengas mas dinero, sin cambiar de plan "
                 "cada vez.");

    if (out->viable_positions == 1)
        add_note(out, "Con %s EUR solo cabe UNA posicion. El motivo: una comision de %s "
                      "EUR sobre una orden mas pequena que %s EUR ya se lleva mas del "
                      "%.0f%%, y eso es mas de lo que un fondo indexado te cuesta en "
                      "TRES ANIOS.",
                 money_format(cash, b1, sizeof b1),
                 money_format(g_commission, b2, sizeof b2),
                 money_format(out->min_order, b3, sizeof b3),
                 g_max_pct * 100.0);

    if (out->leftover > 0 && out->leftover < out->min_order)
        add_note(out, "Te sobran %s EUR sin invertir. Dejalos para la siguiente "
                      "aportacion: una orden de ese importe no compensa la comision.",
                 money_format(out->leftover, b1, sizeof b1));

    if (hr && hr->n > 0) {
        for (size_t i = 0; i < hr->n; i++) {
            if (hr->item[i].weight < 0.60) continue;
            add_note(out, "Ya tienes el %.0f%% en %s. Este plan diversifica hacia otras "
                          "cosas a proposito: no se propone ampliar lo que ya te domina "
                          "la cartera.",
                     hr->item[i].weight * 100.0, hr->item[i].ticker);
            break;
        }
    }

    add_note(out, "Las comisiones asumidas son %s EUR por orden. Si tu broker cobra otra "
                  "cosa, el numero de compras que compensan cambia: con comisiones mas "
                  "altas, menos compras y mas grandes.",
             money_format(g_commission, b1, sizeof b1));

    return OK;
}
