#include "core.h"
#include "../analytics/stats.h"
#include "../core/log.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void add_pro(CoreFund *f, const char *fmt, ...)
{
    if (f->n_pros >= CORE_MAX_REASONS) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(f->pros[f->n_pros], sizeof f->pros[0], fmt, ap);
    va_end(ap);
    f->n_pros++;
}

static void add_con(CoreFund *f, const char *fmt, ...)
{
    if (f->n_cons >= CORE_MAX_REASONS) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(f->cons[f->n_cons], sizeof f->cons[0], fmt, ap);
    va_end(ap);
    f->n_cons++;
}

/* Rentabilidad anualizada, volatilidad y peor caída a partir de las barras.
 * Se usa el cierre ajustado: sin ajustar, un fondo de dividendos parece rendir
 * mucho menos de lo que rinde. */
static void series_stats(const Bar *b, size_t n, CoreFund *f)
{
    f->cagr = f->volatility = f->max_dd = NA;
    f->years = 0;
    if (n < 60) return;

    double first = b[0].adj_close, last = b[n - 1].adj_close;
    if (!(first > 0) || !(last > 0)) return;

    double days = (double)(b[n - 1].d - b[0].d);
    if (days < 365) return;
    double years = days / 365.25;
    f->years = (int)(years + 0.5);
    f->cagr = pow(last / first, 1.0 / years) - 1.0;

    double sum = 0, sum2 = 0;
    size_t k = 0;
    double peak = b[0].adj_close, worst = 0;
    for (size_t i = 1; i < n; i++) {
        double p0 = b[i - 1].adj_close, p1 = b[i].adj_close;
        if (p0 > 0 && p1 > 0) {
            double r = log(p1 / p0);
            sum += r; sum2 += r * r; k++;
        }
        if (p1 > peak) peak = p1;
        if (peak > 0) {
            double dd = (p1 - peak) / peak;
            if (dd < worst) worst = dd;
        }
    }
    if (k > 2) {
        double mean = sum / (double)k;
        double var = (sum2 - (double)k * mean * mean) / (double)(k - 1);
        if (var > 0) f->volatility = sqrt(var) * sqrt(252.0);
    }
    f->max_dd = worst;
}

/* --------------------------------------------------------------- carga --- */

typedef struct { CoreFund *v; size_t n, cap; } FundList;

static bool collect(const Instrument *in, void *ud)
{
    FundList *fl = (FundList *)ud;
    if (in->kind[0] != 'e') return true;          /* solo ETF */
    if (fl->n >= fl->cap) return true;
    CoreFund *f = &fl->v[fl->n];
    memset(f, 0, sizeof *f);
    snprintf(f->ticker, sizeof f->ticker, "%s", in->ticker);
    snprintf(f->name, sizeof f->name, "%s", in->name[0] ? in->name : in->ticker);
    f->expense_ratio = NA;
    fl->n++;
    return true;
}

/* ¿Puede comprarlo un particular desde la UE? Los fondos domiciliados en
 * EE.UU. no, por la normativa PRIIPs: no publican el KID obligatorio. */
static bool core_fund_buyable(const CoreFund *f)
{
    return !(f->domicile[0] == 'U' && f->domicile[1] == 'S');
}

/* Amplitud del fondo: MENOR es mas amplio. El mismo criterio que usa el plan
 * de compra, porque tener dos partes del sistema eligiendo con reglas
 * distintas produce recomendaciones que se contradicen entre si. */
static int core_breadth(const CoreFund *f)
{
    if (strcmp(f->coverage, "mundo") == 0)         return 0;
    if (strcmp(f->coverage, "desarrollados") == 0) return 1;
    if (strcmp(f->coverage, "exeeuu") == 0)        return 2;
    if (strcmp(f->coverage, "eeuu") == 0)          return 3;
    if (strcmp(f->coverage, "emergentes") == 0)    return 5;
    return 4;
}

/* -------------------------------------------------------------- juicio --- */

/* El coste manda. Entre dos fondos que replican lo mismo, el barato gana
 * siempre: son el mismo producto con distinta factura. */
static void judge(CoreFund *f, double cheapest_in_role)
{
    if (!core_fund_buyable(f))
        add_con(f, "NO lo puedes comprar desde Espana: esta domiciliado en EE.UU. y no "
                   "publica el KID que exige la normativa europea PRIIPs. Tu broker "
                   "rechazara la orden. Aparece aqui solo como referencia de precio y "
                   "coste; el equivalente europeo (UCITS) hace lo mismo.");

    if (!IS_NA(f->expense_ratio)) {
        if (f->expense_ratio <= 0.0007)
            add_pro(f, "Coste practicamente nulo: %.2f%% al anio. Sobre 10.000 EUR son "
                       "%.0f EUR anuales.", f->expense_ratio * 100.0,
                    f->expense_ratio * 10000.0);
        else if (f->expense_ratio <= 0.0020)
            add_pro(f, "Coste bajo: %.2f%% al anio (%.0f EUR por cada 10.000).",
                    f->expense_ratio * 100.0, f->expense_ratio * 10000.0);
        else
            add_con(f, "Coste alto para un fondo indexado: %.2f%% al anio, %.0f EUR por "
                       "cada 10.000. A treinta anios eso se lleva una parte grande del "
                       "resultado sin darte nada a cambio.",
                    f->expense_ratio * 100.0, f->expense_ratio * 10000.0);

        if (!IS_NA(cheapest_in_role) && f->expense_ratio > cheapest_in_role * 1.5)
            add_con(f, "Hay alternativas del mismo tipo al %.2f%%: estas pagando %.0fx mas "
                       "por un producto equivalente.",
                    cheapest_in_role * 100.0, f->expense_ratio / cheapest_in_role);
    }

    if (!IS_NA(f->cagr) && f->years >= 10)
        add_pro(f, "%d anios de historia: %.1f%% anual, con una peor caida del %.0f%%.",
                f->years, f->cagr * 100.0, IS_NA(f->max_dd) ? 0.0 : f->max_dd * 100.0);
    else if (f->years > 0 && f->years < 10)
        add_con(f, "Solo %d anios de historia: no ha pasado por un ciclo completo.",
                f->years);

    if (!IS_NA(f->max_dd) && f->max_dd < -0.45)
        add_con(f, "Llego a caer un %.0f%% en el peor momento. Si eso te haria vender, "
                   "este fondo no es para ti por barato que sea.", f->max_dd * 100.0);

    if (strcmp(f->role, "nucleo") == 0)
        add_pro(f, "Es un fondo de mercado amplio: compras el conjunto, no una apuesta. "
                   "No tienes que acertar con ninguna empresa.");
    else if (strcmp(f->role, "sector") == 0)
        add_con(f, "Es una apuesta sectorial, no diversificacion: concentra en un solo "
                   "sector y te obliga a acertar con cual y con cuando.");
    else if (strcmp(f->role, "factor") == 0)
        add_con(f, "Es una apuesta de factor. Los factores funcionan a decadas y pasan "
                   "periodos largos por detras del mercado; hay que aguantarlos.");
    else if (strcmp(f->role, "bonos") == 0)
        add_pro(f, "Renta fija: rinde menos, pero amortigua las caidas de la bolsa y "
                   "hace que la cartera sea aguantable.");
    else if (strcmp(f->role, "real") == 0)
        add_con(f, "Activo real: no genera beneficios ni dividendos, solo cambia de "
                   "precio. Su papel es cubrir, no rendir.");
}

/* ---------------------------------------------------------------- plan --- */

Err core_build(Arena *a, Db *db, Date as_of, const Portfolio *pf,
               double core_weight, Cents investable, CorePlan *out)
{
    memset(out, 0, sizeof *out);
    if (core_weight < 0) core_weight = 0;
    if (core_weight > 1) core_weight = 1;
    out->core_weight = core_weight;

    enum { MAX_FUNDS = 128 };
    CoreFund *v = ARENA_ARR(a, CoreFund, MAX_FUNDS);
    if (!v) return ERR_MEM;
    FundList fl = { v, 0, MAX_FUNDS };
    TRY(db_instrument_each_priced(db, collect, &fl));

    if (fl.n == 0)
        return err_setf(ERR_DATA, "no hay ningun fondo marcado: ejecuta "
                                  "'invest mark-etf --file universo/etf.txt'");

    Cents total = pf ? pf->total_value : 0;
    if (investable > 0) total += investable;

    for (size_t i = 0; i < fl.n; i++) {
        CoreFund *f = &v[i];
        int64_t id = 0;
        if (db_instrument_id(db, f->ticker, &id) != OK) continue;
        db_instrument_fund(db, id, &f->expense_ratio, f->role, sizeof f->role,
                           f->domicile, sizeof f->domicile,
                           f->coverage, sizeof f->coverage);

        Bar *bars = NULL;
        size_t nb = 0;
        if (db_price_load(db, a, id, 0, as_of, &bars, &nb) == OK && nb > 0) {
            series_stats(bars, nb, f);
            f->price = (Cents)llround(bars[nb - 1].close * 100.0);
        }

        for (size_t j = 0; pf && j < pf->n; j++) {
            if (strcmp(pf->pos[j].ticker, f->ticker) != 0) continue;
            f->in_portfolio = true;
            f->weight_now = pf->pos[j].weight;
        }
    }

    /* El más barato de cada papel: la referencia contra la que se juzga al
     * resto. Dos fondos que replican el mismo indice son el mismo producto. */
    for (size_t i = 0; i < fl.n; i++) {
        double cheapest = NA;
        for (size_t j = 0; j < fl.n; j++) {
            if (strcmp(v[i].role, v[j].role) != 0) continue;
            if (IS_NA(v[j].expense_ratio)) continue;
            if (!core_fund_buyable(&v[j])) continue;   /* no vale de referencia */
            if (IS_NA(cheapest) || v[j].expense_ratio < cheapest)
                cheapest = v[j].expense_ratio;
        }
        judge(&v[i], cheapest);
    }

    /* Elegir el núcleo.
     *
     * PRIMERA CONDICIÓN, y no es negociable: que se pueda comprar. Un ETF
     * domiciliado en EE.UU. no lo puede comprar un particular de la UE, porque
     * no publica el KID que exige PRIIPs y el broker rechaza la orden. El
     * sistema recomendaba ITOT, que era exactamente eso: un consejo imposible
     * de ejecutar. Un consejo que no se puede seguir es peor que ninguno,
     * porque hace perder el tiempo y la confianza.
     *
     * Entre los que sí se pueden comprar, el más barato con al menos diez años
     * de historia; si ninguno los tiene, el más barato sin más. */
    CoreFund *pick = NULL;
    for (int relax = 0; relax < 2 && !pick; relax++) {
        for (size_t i = 0; i < fl.n; i++) {
            CoreFund *f = &v[i];
            if (strcmp(f->role, "nucleo") != 0) continue;
            if (IS_NA(f->expense_ratio)) continue;
            if (!core_fund_buyable(f)) continue;
            if (relax == 0 && f->years < 10) continue;
            if (!pick) { pick = f; continue; }
            /* Amplitud primero, coste como desempate: la diferencia entre
             * comprar un pais y comprar el mundo pesa mas que unas centesimas
             * de comision anual. */
            int bf = core_breadth(f), bp = core_breadth(pick);
            if (bf < bp || (bf == bp && f->expense_ratio < pick->expense_ratio))
                pick = f;
        }
    }

    if (pick) {
        pick->recommended = true;
        pick->weight_target = core_weight;
        out->n_recommended = 1;
        out->core_cost_annual = IS_NA(pick->expense_ratio) ? NA
                              : pick->expense_ratio * core_weight;

        Cents want = (Cents)llround(core_weight * (double)total);
        Cents have = (Cents)llround(pick->weight_now * (double)total);
        Cents gap = want - have;
        if (gap > 0 && pick->price > 0) {
            Cents budget = (investable > 0 && gap > investable) ? investable : gap;
            double q = floor((double)budget / (double)pick->price);
            if (q >= 1) {
                pick->qty = q;
                pick->amount = (Cents)llround(q * (double)pick->price);
            }
        }

        snprintf(pick->headline, sizeof pick->headline,
                 "El nucleo de la cartera. %.0f%% del total en un solo fondo que compra "
                 "el mercado entero al %.2f%% anual.",
                 core_weight * 100.0,
                 IS_NA(pick->expense_ratio) ? 0.0 : pick->expense_ratio * 100.0);
    }

    for (size_t i = 0; i < fl.n; i++) {
        CoreFund *f = &v[i];
        if (f->recommended) continue;
        if (f->in_portfolio)
            snprintf(f->headline, sizeof f->headline,
                     "Ya lo tienes (%.1f%% de la cartera). Mantener; cambiar de fondo "
                     "para ahorrar unas centesimas suele costar mas en impuestos de lo "
                     "que ahorra.", f->weight_now * 100.0);
        else
            snprintf(f->headline, sizeof f->headline,
                     "Alternativa de tipo '%s'. No es la elegida%s.",
                     f->role[0] ? f->role : "sin clasificar",
                     IS_NA(f->expense_ratio) ? ""
                        : (pick && !IS_NA(pick->expense_ratio) &&
                           f->expense_ratio > pick->expense_ratio)
                          ? ", porque hay algo equivalente mas barato" : "");
    }

    /* El razonamiento del reparto va por escrito: es una decisión de diseño con
     * consecuencias, no un número que sale de un modelo. */
    /* El reparto se explica por escrito y sin afirmar resultados concretos del
     * backtest: de eso se encarga la nota que los lee de la base. Aqui solo se
     * justifica la ASIMETRIA, que no depende del periodo probado. */
    snprintf(out->rationale, sizeof out->rationale,
             "El %.0f%% va al nucleo indexado y el %.0f%% restante a la seleccion de "
             "acciones. El reparto se inclina al nucleo por una asimetria: el nucleo "
             "cuesta %.2f%% al anio, no rota y no exige acertar con ninguna empresa; la "
             "seleccion paga comisiones e impuestos cada vez que se mueve y necesita una "
             "ventaja DEMOSTRADA para compensarlo. Mientras el backtest no supere el "
             "Deflated Sharpe, esa ventaja no esta demostrada y la carga de la prueba "
             "recae en la seleccion, no en el indice. Cambialo con --core si tu lectura "
             "de los datos es otra.",
             core_weight * 100.0, (1.0 - core_weight) * 100.0,
             IS_NA(out->core_cost_annual) ? 0.0 : out->core_cost_annual * 100.0);

    out->fund = v;
    out->n = fl.n;
    return OK;
}
