#include "fundamentals.h"
#include "stats.h"
#include "../core/log.h"
#include "../core/vec.h"
#include "../data/concepts.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* Mapa concepto canónico -> campo de FinPeriod. Es la única parte que hay que
 * tocar al añadir un concepto nuevo. */
typedef struct { const char *concept; size_t off; } FieldMap;

#define F(name) { #name, offsetof(FinPeriod, name) }

static const FieldMap k_fields[] = {
    F(revenue), F(cogs), F(gross_profit), F(rnd), F(sga), F(opex), F(ebit),
    F(interest_expense), F(pretax_income), F(tax_expense), F(net_income),
    F(eps_basic), F(eps_diluted), F(shares_basic), F(shares_diluted),
    F(assets), F(current_assets), F(cash), F(short_term_inv), F(receivables),
    F(inventory), F(ppe_net), F(goodwill), F(intangibles),
    F(liabilities), F(current_liabilities), F(debt_current), F(debt_noncurrent),
    F(equity), F(minority_interest), F(retained_earnings), F(shares_outstanding),
    F(cfo), F(cfi), F(cff), F(capex), F(dep_amort), F(sbc),
    F(dividends_paid), F(buybacks), F(stock_issued),
};
#define NFIELDS (sizeof k_fields / sizeof *k_fields)

static double *field_ptr(FinPeriod *p, size_t off)
{
    return (double *)((char *)p + off);
}

double fin_field(const FinPeriod *p, const char *concept)
{
    for (size_t i = 0; i < NFIELDS; i++)
        if (strcmp(k_fields[i].concept, concept) == 0)
            return *(const double *)((const char *)p + k_fields[i].off);
    return NA;
}

static void period_init(FinPeriod *p, Date end, char ptype)
{
    memset(p, 0, sizeof *p);
    p->period_end = end;
    p->period_start = DATE_INVALID;
    p->filed = DATE_INVALID;
    p->ptype = ptype;
    for (size_t i = 0; i < NFIELDS; i++) *field_ptr(p, k_fields[i].off) = NA;
}

/* ------------------------------------------------------------- alineado --- */

static int find_period(FinPeriod *arr, size_t n, Date end)
{
    for (size_t i = 0; i < n; i++) if (arr[i].period_end == end) return (int)i;
    return -1;
}

/* Carga todos los conceptos de un tipo de periodo y los cruza por fecha. */
static Err load_aligned(Arena *a, Db *db, int64_t id, Date as_of, char ptype,
                        FinPeriod **out, size_t *n_out)
{
    *out = NULL; *n_out = 0;

    VEC(FinPeriod) rows;
    vec_init(&rows);

    size_t ncd = 0;
    const ConceptDef *cds = concepts_all(&ncd);
    size_t mark = arena_mark(a);

    for (size_t i = 0; i < NFIELDS; i++) {
        const ConceptDef *cd = concept_by_name(k_fields[i].concept);
        if (!cd) continue;
        /* Los saldos sólo existen como instantáneos y los flujos nunca. */
        if ((ptype == PT_INSTANT) != (cd->kind == CK_INSTANT)) continue;

        Fact *f = NULL;
        size_t nf = 0;
        Err e = db_fact_series(db, a, id, cd->name, ptype, as_of, &f, &nf);
        if (e != OK) { vec_free(&rows); arena_release(a, mark); return e; }

        for (size_t j = 0; j < nf; j++) {
            int idx = find_period(rows.data, rows.len, f[j].period_end);
            if (idx < 0) {
                FinPeriod p;
                period_init(&p, f[j].period_end, ptype);
                if (!vec_push(&rows, p)) { vec_free(&rows); arena_release(a, mark); return ERR_MEM; }
                idx = (int)rows.len - 1;
            }
            *field_ptr(&rows.data[idx], k_fields[i].off) = f[j].val;
            if (f[j].filed > rows.data[idx].filed) rows.data[idx].filed = f[j].filed;
            if (rows.data[idx].period_start == DATE_INVALID)
                rows.data[idx].period_start = f[j].period_start;
        }
    }
    arena_release(a, mark);
    (void)cds; (void)ncd;

    if (rows.len == 0) { vec_free(&rows); return OK; }

    /* Orden ascendente por fecha de cierre. */
    for (size_t i = 1; i < rows.len; i++) {
        FinPeriod key = rows.data[i];
        size_t j = i;
        while (j > 0 && rows.data[j - 1].period_end > key.period_end) {
            rows.data[j] = rows.data[j - 1];
            j--;
        }
        rows.data[j] = key;
    }

    size_t n = rows.len;
    FinPeriod *dst = ARENA_ARR(a, FinPeriod, n);
    if (!dst) { vec_free(&rows); return ERR_MEM; }
    memcpy(dst, rows.data, n * sizeof(FinPeriod));
    vec_free(&rows);

    *out = dst;
    *n_out = n;
    return OK;
}

/* Fusiona los saldos de balance en los periodos de PyG que cierran el mismo día:
 * un ejercicio necesita cuenta de resultados Y balance para calcular un ROE. */
static void merge_instants(FinPeriod *dst, size_t ndst,
                           const FinPeriod *inst, size_t ninst)
{
    for (size_t i = 0; i < ndst; i++) {
        for (size_t j = 0; j < ninst; j++) {
            if (inst[j].period_end != dst[i].period_end) continue;
            for (size_t k = 0; k < NFIELDS; k++) {
                const ConceptDef *cd = concept_by_name(k_fields[k].concept);
                if (!cd || cd->kind != CK_INSTANT) continue;
                double v = *(const double *)((const char *)&inst[j] + k_fields[k].off);
                if (!IS_NA(v)) *field_ptr(&dst[i], k_fields[k].off) = v;
            }
            if (inst[j].filed > dst[i].filed) dst[i].filed = inst[j].filed;
            break;
        }
    }
}

/* ------------------------------------------------------- Q4 y TTM --------- */

/* Cómo se agrega un campo al pasar de trimestres a año, o al revés.
 *
 * La distinción que falta en XBRL: el número medio de acciones es de tipo
 * "duración" igual que las ventas, pero NO se suma. Si se trata como un flujo,
 * el Q4 derivado sale como (acciones del año - 3 x acciones) = negativo, y la
 * dilución calculada después es pura fantasía. */
typedef enum { AGG_SUM, AGG_AVG, AGG_STOCK } AggKind;

static AggKind agg_kind(size_t field_idx)
{
    const char *n = k_fields[field_idx].concept;
    const ConceptDef *cd = concept_by_name(n);
    if (!cd || cd->kind == CK_INSTANT) return AGG_STOCK;
    if (strcmp(n, "shares_basic") == 0 || strcmp(n, "shares_diluted") == 0)
        return AGG_AVG;
    return AGG_SUM;
}

/* Muchas empresas —Apple entre ellas— publican el estado de FLUJOS DE CAJA
 * sólo acumulado en los 10-Q: seis meses, nueve meses. Ahí no hay ni un solo
 * trimestre suelto de CFO ni de CapEx, y sin ellos no hay FCF, que es la cifra
 * más importante de todo el sistema.
 *
 * Se recuperan por diferencias: los acumulados de un mismo ejercicio comparten
 * fecha de inicio, así que YTD(9m) - YTD(6m) es el tercer trimestre. */
static Err derive_from_ytd(Arena *a, const FinPeriod *ytd, size_t n_ytd,
                           FinPeriod **qtr, size_t *n_qtr, size_t *derived)
{
    if (n_ytd == 0) return OK;

    VEC(FinPeriod) out;
    vec_init(&out);
    for (size_t i = 0; i < *n_qtr; i++)
        if (!vec_push(&out, (*qtr)[i])) { vec_free(&out); return ERR_MEM; }

    for (size_t i = 0; i < n_ytd; i++) {
        /* Periodo acumulado inmediatamente anterior del mismo ejercicio, es
         * decir, el que empieza el mismo día y termina antes.
         *
         * Hay que mirar en DOS sitios: entre los acumulados (9m contra 6m) y
         * entre los trimestres (6m contra Q1, porque el primer trimestre dura
         * 90 días y EDGAR lo clasifica como trimestre, no como acumulado).
         * Mirando sólo los acumulados se recuperaba un trimestre sí y otro no. */
        const FinPeriod *prev = NULL;
        for (size_t j = 0; j < n_ytd; j++) {
            if (j == i) continue;
            if (ytd[j].period_start != ytd[i].period_start) continue;
            if (ytd[j].period_end >= ytd[i].period_end) continue;
            if (!prev || ytd[j].period_end > prev->period_end) prev = &ytd[j];
        }
        for (size_t j = 0; j < out.len; j++) {
            if (out.data[j].period_start != ytd[i].period_start) continue;
            if (out.data[j].period_end >= ytd[i].period_end) continue;
            if (!prev || out.data[j].period_end > prev->period_end) prev = &out.data[j];
        }
        if (!prev) continue;

        int days = date_diff_days(ytd[i].period_end, prev->period_end);
        if (days < 80 || days > 100) continue;      /* no es un trimestre limpio */

        /* Casi siempre YA existe un trimestre para esa fecha, con la cuenta de
         * resultados pero sin los flujos de caja (que sólo vienen acumulados).
         * Hay que RELLENAR ese trimestre, no descartarlo: si nos lo saltamos,
         * el FCF no aparece nunca. */
        int existing = find_period(out.data, out.len, ytd[i].period_end);
        if (existing >= 0) {
            FinPeriod *dst = &out.data[existing];
            bool filled = false;
            for (size_t fi = 0; fi < NFIELDS; fi++) {
                AggKind ak = agg_kind(fi);
                size_t off = k_fields[fi].off;
                double *d = field_ptr(dst, off);
                if (!IS_NA(*d)) continue;            /* el dato directo manda */
                double cur = *(const double *)((const char *)&ytd[i] + off);
                if (ak != AGG_SUM) {
                    /* Medias y saldos no se restan: el valor del acumulado ya
                     * es representativo del periodo. */
                    if (!IS_NA(cur)) *d = cur;
                    continue;
                }
                double pv = *(const double *)((const char *)prev + off);
                if (IS_NA(cur) || IS_NA(pv)) continue;
                *d = cur - pv;
                filled = true;
            }
            if (filled) (*derived)++;
            continue;
        }

        FinPeriod q;
        period_init(&q, ytd[i].period_end, PT_QUARTER);
        q.period_start = prev->period_end + 1;
        q.filed = ytd[i].filed;

        bool any = false;
        for (size_t fi = 0; fi < NFIELDS; fi++) {
            size_t off = k_fields[fi].off;
            double cur = *(const double *)((const char *)&ytd[i] + off);
            if (agg_kind(fi) != AGG_SUM) {
                if (!IS_NA(cur)) *field_ptr(&q, off) = cur;
                continue;
            }
            double pv = *(const double *)((const char *)prev + off);
            if (IS_NA(cur) || IS_NA(pv)) continue;
            *field_ptr(&q, off) = cur - pv;
            any = true;
        }
        if (!any) continue;

        if (!vec_push(&out, q)) { vec_free(&out); return ERR_MEM; }
        (*derived)++;
    }

    size_t n = out.len;
    FinPeriod *dst = ARENA_ARR(a, FinPeriod, n);
    if (!dst) { vec_free(&out); return ERR_MEM; }
    memcpy(dst, out.data, n * sizeof(FinPeriod));
    vec_free(&out);
    *qtr = dst;
    *n_qtr = n;
    return OK;
}

/* Rellena los campos que falten en `dst` con los de `src` para el mismo
 * periodo. Se usa para cruzar los trimestres de PyG con los de flujos
 * derivados del acumulado, que llegan por caminos distintos. */
static void fill_gaps(FinPeriod *dst, size_t ndst, const FinPeriod *src, size_t nsrc)
{
    for (size_t i = 0; i < ndst; i++) {
        for (size_t j = 0; j < nsrc; j++) {
            if (src[j].period_end != dst[i].period_end) continue;
            for (size_t k = 0; k < NFIELDS; k++) {
                size_t off = k_fields[k].off;
                double *d = field_ptr(&dst[i], off);
                double s = *(const double *)((const char *)&src[j] + off);
                if (IS_NA(*d) && !IS_NA(s)) *d = s;
            }
            break;
        }
    }
}

static void sort_periods(FinPeriod *p, size_t n)
{
    for (size_t i = 1; i < n; i++) {
        FinPeriod key = p[i];
        size_t j = i;
        while (j > 0 && p[j - 1].period_end > key.period_end) { p[j] = p[j - 1]; j--; }
        p[j] = key;
    }
}

/* EDGAR no publica el Q4: se reconstruye como ejercicio menos los tres
 * trimestres que caen dentro de él. Sin esto, uno de cada cuatro trimestres
 * falta y cualquier TTM que cruce un cierre de ejercicio sale mal. */
static Err derive_q4(Arena *a, const FinPeriod *ann, size_t n_ann,
                     FinPeriod **qtr, size_t *n_qtr, size_t *derived)
{
    *derived = 0;
    if (n_ann == 0) return OK;

    VEC(FinPeriod) out;
    vec_init(&out);
    for (size_t i = 0; i < *n_qtr; i++)
        if (!vec_push(&out, (*qtr)[i])) { vec_free(&out); return ERR_MEM; }

    for (size_t i = 0; i < n_ann; i++) {
        Date end = ann[i].period_end;
        if (find_period(out.data, out.len, end) >= 0) continue;   /* ya existe */

        /* Los tres trimestres anteriores al cierre, que están a ~91, ~182 y
         * ~273 días. El límite NO puede ser 365: a 364 días está el cierre del
         * ejercicio ANTERIOR, y contarlo hacía que se vieran cuatro periodos y
         * el Q4 no se derivara nunca. */
        const FinPeriod *in_year[3] = { NULL, NULL, NULL };
        for (size_t j = 0; j < *n_qtr; j++) {
            int gap = date_diff_days(end, (*qtr)[j].period_end);
            int slot = -1;
            if (gap >  45 && gap < 135) slot = 0;     /* trimestre anterior */
            else if (gap > 135 && gap < 225) slot = 1;
            else if (gap > 225 && gap < 320) slot = 2;
            if (slot < 0) continue;
            /* Si hay varios candidatos, el más cercano al hueco teórico. */
            if (!in_year[slot]) in_year[slot] = &(*qtr)[j];
        }
        if (!in_year[0] || !in_year[1] || !in_year[2])
            continue;                  /* sin los tres, no se inventa nada */
        size_t k = 3;
        (void)k;

        FinPeriod q4;
        period_init(&q4, end, PT_QUARTER);
        q4.filed = ann[i].filed;

        for (size_t fi = 0; fi < NFIELDS; fi++) {
            size_t off = k_fields[fi].off;
            double y = *(const double *)((const char *)&ann[i] + off);
            AggKind ak = agg_kind(fi);
            if (ak != AGG_SUM) {
                /* Saldos: el balance de cierre YA es el del Q4.
                 * Medias (acciones): restar daría un número negativo absurdo. */
                *field_ptr(&q4, off) = y;
                continue;
            }
            if (IS_NA(y)) continue;
            double s = 0;
            bool ok = true;
            for (size_t m = 0; m < 3; m++) {
                double v = *(const double *)((const char *)in_year[m] + off);
                if (IS_NA(v)) { ok = false; break; }
                s += v;
            }
            if (ok) *field_ptr(&q4, off) = y - s;
        }

        if (!vec_push(&out, q4)) { vec_free(&out); return ERR_MEM; }
        (*derived)++;
    }

    /* Reordenar por fecha. */
    for (size_t i = 1; i < out.len; i++) {
        FinPeriod key = out.data[i];
        size_t j = i;
        while (j > 0 && out.data[j - 1].period_end > key.period_end) {
            out.data[j] = out.data[j - 1];
            j--;
        }
        out.data[j] = key;
    }

    size_t n = out.len;
    FinPeriod *dst = ARENA_ARR(a, FinPeriod, n);
    if (!dst) { vec_free(&out); return ERR_MEM; }
    memcpy(dst, out.data, n * sizeof(FinPeriod));
    vec_free(&out);

    *qtr = dst;
    *n_qtr = n;
    return OK;
}

/* TTM: flujos = suma de los 4 últimos trimestres; saldos = último conocido. */
static bool build_ttm(const FinPeriod *qtr, size_t n_qtr,
                      const FinPeriod *ann, size_t n_ann, FinPeriod *out)
{
    if (n_qtr >= 4) {
        const FinPeriod *last4[4];
        for (size_t i = 0; i < 4; i++) last4[i] = &qtr[n_qtr - 4 + i];

        /* Los cuatro trimestres deben cubrir aproximadamente un año: si hay un
         * agujero, sumarlos daría un "TTM" de nueve meses disfrazado. */
        int span = date_diff_days(last4[3]->period_end, last4[0]->period_end);
        if (span < 240 || span > 300) return false;

        period_init(out, last4[3]->period_end, 'T');
        out->filed = last4[3]->filed;

        for (size_t fi = 0; fi < NFIELDS; fi++) {
            size_t off = k_fields[fi].off;
            AggKind ak = agg_kind(fi);

            if (ak == AGG_STOCK) {   /* saldo: el del último trimestre */
                *field_ptr(out, off) = *(const double *)((const char *)last4[3] + off);
                continue;
            }
            double s = 0;
            int k = 0;
            bool hole = false;
            for (size_t m = 0; m < 4; m++) {
                double v = *(const double *)((const char *)last4[m] + off);
                if (IS_NA(v)) { hole = true; continue; }
                s += v;
                k++;
            }
            if (ak == AGG_AVG) {
                /* Media de los que haya: el número medio de acciones cambia
                 * poco de trimestre a trimestre, así que un hueco no invalida. */
                if (k > 0) *field_ptr(out, off) = s / k;
            } else if (!hole) {
                /* Un flujo con un trimestre ausente daría un "TTM" de 9 meses
                 * disfrazado de 12: mejor NaN. */
                *field_ptr(out, off) = s;
            }
        }
        return true;
    }

    if (n_ann > 0) {                    /* sin trimestres, el último ejercicio */
        *out = ann[n_ann - 1];
        out->ptype = 'T';
        return true;
    }
    return false;
}

/* Rellena lo que se puede deducir de otras partidas.
 *
 * El caso importante: hay empresas grandes —Merck, Chevron— que NO publican
 * OperatingIncomeLoss en ningun periodo. Sin EBIT no hay EV/EBIT, ni ROIC, ni
 * EBITDA, ni cobertura de intereses, ni Altman: la empresa entera desaparece
 * del score. Se deriva desde el resultado antes de impuestos deshaciendo el
 * gasto financiero. Es una aproximacion (ignora los resultados no operativos),
 * pero es la convencion habitual y es infinitamente mejor que un hueco. */
static void derive_missing(FinPeriod *p)
{
    if (IS_NA(p->gross_profit) && !IS_NA(p->revenue) && !IS_NA(p->cogs))
        p->gross_profit = p->revenue - p->cogs;

    if (IS_NA(p->ebit) && !IS_NA(p->pretax_income) && !IS_NA(p->interest_expense))
        p->ebit = p->pretax_income + p->interest_expense;

    if (IS_NA(p->pretax_income) && !IS_NA(p->net_income) && !IS_NA(p->tax_expense))
        p->pretax_income = p->net_income + p->tax_expense;
}

/* ---------------------------------------------------------------- carga --- */

Err fin_load(Arena *a, Db *db, int64_t instrument_id, Date as_of, Fin *out)
{
    memset(out, 0, sizeof *out);
    out->as_of = as_of;

    FinPeriod *inst = NULL, *ytd = NULL;
    size_t n_inst = 0, n_ytd = 0;
    TRY(load_aligned(a, db, instrument_id, as_of, PT_INSTANT, &inst, &n_inst));
    TRY(load_aligned(a, db, instrument_id, as_of, PT_ANNUAL, &out->ann, &out->n_ann));
    TRY(load_aligned(a, db, instrument_id, as_of, PT_QUARTER, &out->qtr, &out->n_qtr));
    TRY(load_aligned(a, db, instrument_id, as_of, PT_YTD, &ytd, &n_ytd));

    merge_instants(out->ann, out->n_ann, inst, n_inst);

    /* Primero los trimestres escondidos en los acumulados (flujos de caja),
     * luego el Q4 que sólo existe dentro del 10-K. El orden importa: el Q4 se
     * calcula restando los otros tres, que tienen que estar ya completos. */
    size_t from_ytd = 0;
    FinPeriod *qtr_ytd = out->qtr;
    size_t n_qtr_ytd = out->n_qtr;
    TRY(derive_from_ytd(a, ytd, n_ytd, &qtr_ytd, &n_qtr_ytd, &from_ytd));
    sort_periods(qtr_ytd, n_qtr_ytd);
    /* Los trimestres derivados traen sólo flujos; los originales, sólo PyG.
     * Se cruzan para tener trimestres completos. */
    fill_gaps(qtr_ytd, n_qtr_ytd, out->qtr, out->n_qtr);
    out->qtr = qtr_ytd;
    out->n_qtr = n_qtr_ytd;
    out->ytd_derived = from_ytd;

    merge_instants(out->qtr, out->n_qtr, inst, n_inst);

    TRY(derive_q4(a, out->ann, out->n_ann, &out->qtr, &out->n_qtr, &out->q4_derived));
    merge_instants(out->qtr, out->n_qtr, inst, n_inst);

    /* Antes de construir el TTM: si el EBIT se deriva por trimestre, el TTM
     * lo suma correctamente en vez de heredar el hueco. */
    for (size_t i = 0; i < out->n_ann; i++) derive_missing(&out->ann[i]);
    for (size_t i = 0; i < out->n_qtr; i++) derive_missing(&out->qtr[i]);

    out->has_ttm = build_ttm(out->qtr, out->n_qtr, out->ann, out->n_ann, &out->ttm);
    if (out->has_ttm) derive_missing(&out->ttm);
    return OK;
}

const FinPeriod *fin_base(const Fin *f, bool *used_ttm)
{
    if (used_ttm) *used_ttm = false;
    const FinPeriod *ann = f->n_ann ? &f->ann[f->n_ann - 1] : NULL;
    if (!f->has_ttm) return ann;

    /* Piezas sin las cuales el TTM no sirve para valorar ni para puntuar. */
    const FinPeriod *t = &f->ttm;
    bool complete = !IS_NA(t->revenue) && !IS_NA(t->ebit) &&
                    !IS_NA(t->net_income) && !IS_NA(t->cfo);
    if (!complete && ann) return ann;

    if (used_ttm) *used_ttm = true;
    return t;
}

/* -------------------------------------------------------------- métricas --- */

/* Divisiones seguras: cualquier NaN o denominador nulo se propaga como NaN.
 * Esto es la diferencia entre "no lo sé" y un cero que parece un dato. */
static double sdiv(double num, double den)
{
    if (IS_NA(num) || IS_NA(den) || den == 0.0) return NA;
    return num / den;
}

/* Suma tratando el ausente como 0 SÓLO donde la ausencia significa
 * "esta partida no existe en esta empresa" (p.ej. no tener deuda a corto). */
static double sum_opt(double a2, double b)
{
    if (IS_NA(a2) && IS_NA(b)) return NA;
    return (IS_NA(a2) ? 0 : a2) + (IS_NA(b) ? 0 : b);
}

static double avg2(double a2, double b)
{
    if (IS_NA(a2)) return b;
    if (IS_NA(b)) return a2;
    return 0.5 * (a2 + b);
}

void fin_metrics(const FinPeriod *p, const FinPeriod *prev, FinMetrics *out)
{
    memset(out, 0, sizeof *out);
    double *all = (double *)out;
    for (size_t i = 0; i < sizeof(FinMetrics) / sizeof(double); i++) all[i] = NA;
    out->used_avg = (prev != NULL);

    /* Beneficio bruto: si no lo publican, se deriva. */
    double gp = p->gross_profit;
    if (IS_NA(gp) && !IS_NA(p->revenue) && !IS_NA(p->cogs)) gp = p->revenue - p->cogs;

    double ebitda = (!IS_NA(p->ebit) && !IS_NA(p->dep_amort)) ? p->ebit + p->dep_amort : NA;
    double fcf    = (!IS_NA(p->cfo) && !IS_NA(p->capex)) ? p->cfo - p->capex : NA;

    out->ebitda = ebitda;
    out->fcf = fcf;
    out->fcf_ex_sbc = (!IS_NA(fcf) && !IS_NA(p->sbc)) ? fcf - p->sbc : NA;
    out->owner_earnings = (!IS_NA(p->net_income) && !IS_NA(p->dep_amort) && !IS_NA(p->capex))
                        ? p->net_income + p->dep_amort - p->capex : NA;

    /* Márgenes */
    out->gross_margin  = sdiv(gp, p->revenue);
    out->oper_margin   = sdiv(p->ebit, p->revenue);
    out->net_margin    = sdiv(p->net_income, p->revenue);
    out->fcf_margin    = sdiv(fcf, p->revenue);
    out->ebitda_margin = sdiv(ebitda, p->revenue);

    /* Saldos medios si tenemos el periodo anterior; si no, de cierre. */
    double eq  = prev ? avg2(p->equity, prev->equity) : p->equity;
    double ast = prev ? avg2(p->assets, prev->assets) : p->assets;

    out->roe = sdiv(p->net_income, eq);
    out->roa = sdiv(p->net_income, ast);
    out->gross_profitability = sdiv(gp, ast);       /* Novy-Marx */

    /* Tipo impositivo efectivo, acotado: un tipo negativo o >60% suele venir de
     * un evento extraordinario y contaminaría el NOPAT. */
    double tr = sdiv(p->tax_expense, p->pretax_income);
    if (!IS_NA(tr) && (tr < 0.0 || tr > 0.6)) tr = NA;
    if (IS_NA(tr)) tr = 0.21;                        /* tipo federal US por defecto */
    out->tax_rate = tr;

    out->nopat = IS_NA(p->ebit) ? NA : p->ebit * (1.0 - tr);

    double debt = sum_opt(p->debt_current, p->debt_noncurrent);
    out->total_debt = debt;
    double liquid = sum_opt(p->cash, p->short_term_inv);
    out->net_debt = (IS_NA(debt) && IS_NA(liquid)) ? NA
                  : (IS_NA(debt) ? 0 : debt) - (IS_NA(liquid) ? 0 : liquid);

    /* Capital invertido = fondos propios + deuda - caja. Es el capital que el
     * negocio realmente necesita para funcionar. */
    double ic = NA;
    if (!IS_NA(p->equity)) {
        ic = p->equity + (IS_NA(debt) ? 0 : debt) - (IS_NA(liquid) ? 0 : liquid);
        if (ic <= 0) ic = NA;            /* capital negativo hace el ROIC absurdo */
    }
    double ic_prev = NA;
    if (prev && !IS_NA(prev->equity)) {
        double d2 = sum_opt(prev->debt_current, prev->debt_noncurrent);
        double l2 = sum_opt(prev->cash, prev->short_term_inv);
        ic_prev = prev->equity + (IS_NA(d2) ? 0 : d2) - (IS_NA(l2) ? 0 : l2);
        if (ic_prev <= 0) ic_prev = NA;
    }
    out->invested_capital = ic;
    out->roic = sdiv(out->nopat, prev ? avg2(ic, ic_prev) : ic);

    /* ROIC sin fondo de comercio: separa el rendimiento del negocio del precio
     * pagado por las adquisiciones. Las dos cifras dicen cosas distintas. */
    if (!IS_NA(ic) && !IS_NA(p->goodwill)) {
        double ic_ex = ic - p->goodwill;
        out->roic_ex_goodwill = (ic_ex > 0) ? sdiv(out->nopat, ic_ex) : NA;
    }

    /* Calidad del beneficio */
    out->cash_conversion = sdiv(p->cfo, ebitda);
    out->accruals = sdiv((IS_NA(p->net_income) || IS_NA(p->cfo)) ? NA : p->net_income - p->cfo,
                         ast);

    /* Solvencia */
    out->net_debt_ebitda   = sdiv(out->net_debt, ebitda);
    out->interest_coverage = sdiv(p->ebit, p->interest_expense);
    out->current_ratio     = sdiv(p->current_assets, p->current_liabilities);
    out->debt_to_equity    = sdiv(debt, p->equity);
    out->equity_ratio      = sdiv(p->equity, p->assets);
    out->asset_turnover    = sdiv(p->revenue, ast);

    /* Dilución: positivo = te están diluyendo. */
    if (prev && !IS_NA(p->shares_diluted) && !IS_NA(prev->shares_diluted) &&
        prev->shares_diluted > 0)
        out->dilution_1y = p->shares_diluted / prev->shares_diluted - 1.0;

    /* Retorno al accionista en caja (dividendos + recompras). */
    double payout = sum_opt(p->dividends_paid, p->buybacks);
    out->shareholder_payout = payout;
}

/* ------------------------------------------------------------ crecimiento --- */

static double cagr_field(const Fin *f, size_t off, int years)
{
    if (f->n_ann < (size_t)years + 1) return NA;
    const FinPeriod *last = &f->ann[f->n_ann - 1];
    const FinPeriod *first = &f->ann[f->n_ann - 1 - (size_t)years];
    double a2 = *(const double *)((const char *)first + off);
    double b  = *(const double *)((const char *)last + off);
    return cagr(a2, b, (double)years);
}

void fin_growth(const Fin *f, FinGrowth *out)
{
    memset(out, 0, sizeof *out);
    double *all = (double *)out;
    for (size_t i = 0; i < sizeof(FinGrowth) / sizeof(double); i++) all[i] = NA;

    out->revenue_cagr_3  = cagr_field(f, offsetof(FinPeriod, revenue), 3);
    out->revenue_cagr_5  = cagr_field(f, offsetof(FinPeriod, revenue), 5);
    out->revenue_cagr_10 = cagr_field(f, offsetof(FinPeriod, revenue), 10);
    out->ebit_cagr_5     = cagr_field(f, offsetof(FinPeriod, ebit), 5);
    out->eps_cagr_5      = cagr_field(f, offsetof(FinPeriod, eps_diluted), 5);
    out->equity_cagr_5   = cagr_field(f, offsetof(FinPeriod, equity), 5);

    /* FCF no es un campo: hay que construir la serie. */
    if (f->n_ann >= 6) {
        size_t i0 = f->n_ann - 6, i1 = f->n_ann - 1;
        double f0 = (!IS_NA(f->ann[i0].cfo) && !IS_NA(f->ann[i0].capex))
                  ? f->ann[i0].cfo - f->ann[i0].capex : NA;
        double f1 = (!IS_NA(f->ann[i1].cfo) && !IS_NA(f->ann[i1].capex))
                  ? f->ann[i1].cfo - f->ann[i1].capex : NA;
        out->fcf_cagr_5 = cagr(f0, f1, 5.0);
    }

    /* Consistencia: una empresa que crece un 8% todos los años es mejor
     * negocio que una que promedia el 12% con años de -30%. */
    if (f->n_ann >= 4) {
        size_t n = f->n_ann > 10 ? 10 : f->n_ann;
        double buf[10];
        for (size_t i = 0; i < n; i++)
            buf[i] = f->ann[f->n_ann - n + i].revenue;
        double g = NA, r2 = NA;
        if (log_trend(buf, n, &g, &r2)) {
            out->revenue_growth_fit = g;
            out->revenue_trend_r2 = r2;
        }
    }
}
