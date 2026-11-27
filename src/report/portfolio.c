#include "portfolio.h"
#include "../analytics/stats.h"
#include "../core/log.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *eur(Cents c, char *b, size_t n)
{
    double v = (double)c / 100.0;
    if (fabs(v) >= 1e6)      snprintf(b, n, "%10.2f M", v / 1e6);
    else if (fabs(v) >= 1e3) snprintf(b, n, "%10.2f k", v / 1e3);
    else                     snprintf(b, n, "%12.2f", v);
    return b;
}

static const char *pctf(double v, char *b, size_t n)
{
    if (IS_NA(v)) snprintf(b, n, "%7s", "n/d");
    else          snprintf(b, n, "%6.2f%%", v * 100.0);
    return b;
}

static void hr(const char *title)
{
    printf("\n== %s ", title);
    for (size_t i = strlen(title) + 4; i < 92; i++) putchar('=');
    putchar('\n');
}

void pf_print_positions(const Portfolio *pf)
{
    char d[12], b1[24], b2[24], b3[24], b4[24];

    printf("\nCARTERA — %s   (%zu operaciones desde %s)\n",
           date_format(pf->as_of, d, sizeof d), pf->n_tx,
           pf->first_tx ? date_format(pf->first_tx, b1, sizeof b1) : "-");

    if (pf->n == 0) {
        puts("\nSin posiciones abiertas. Registra operaciones con 'invest tx add'.");
        return;
    }

    hr("POSICIONES");
    printf("  %-8s %-14s %9s %10s %10s %11s %8s %10s\n",
           "TICKER", "SECTOR", "ACCIONES", "COSTE MED", "PRECIO", "VALOR", "PESO", "LATENTE");
    for (size_t i = 0; i < pf->n; i++) {
        const PosView *p = &pf->pos[i];
        printf("  %-8s %-14.14s %9.2f %10.2f %10.2f %s %7.1f%% %s\n",
               p->ticker, p->sector[0] ? p->sector : "-",
               lots_qty(&p->lots),
               (double)lots_avg_cost(&p->lots) / 100.0,
               (double)p->price / 100.0,
               eur(p->market_value, b1, sizeof b1),
               p->weight * 100.0,
               eur(p->unrealized, b2, sizeof b2));
    }

    hr("RESUMEN");
    printf("  %-28s %s\n", "Valor de las posiciones", eur(pf->market_value, b1, sizeof b1));
    printf("  %-28s %s\n", "Efectivo", eur(pf->cash, b2, sizeof b2));
    printf("  %-28s %s\n", "VALOR TOTAL", eur(pf->total_value, b3, sizeof b3));
    printf("  %-28s %s\n", "Coste de adquisicion", eur(pf->cost_basis, b4, sizeof b4));
    printf("  %-28s %s", "Plusvalia latente", eur(pf->unrealized, b1, sizeof b1));
    if (pf->cost_basis > 0)
        printf("   (%+.2f%%)", 100.0 * (double)pf->unrealized / (double)pf->cost_basis);
    putchar('\n');
    printf("  %-28s %s\n", "Plusvalia realizada", eur(pf->realized_total, b1, sizeof b1));
    printf("  %-28s %s\n", "Dividendos netos", eur(pf->dividends_total, b2, sizeof b2));
    printf("  %-28s %s\n", "Comisiones pagadas", eur(pf->fees_total, b3, sizeof b3));
    printf("  %-28s %s\n", "Aportado (neto)", eur(pf->contributed, b4, sizeof b4));

    /* Rentabilidad simple sobre lo aportado. No es el TWR: con aportaciones
     * irregulares hacen falta las dos medidas y el TWR llega en la fase 3. */
    if (pf->contributed > 0) {
        double gain = (double)(pf->total_value - pf->contributed);
        printf("  %-28s %+.2f%%   (sobre el capital aportado)\n",
               "Resultado acumulado", 100.0 * gain / (double)pf->contributed);
    }
}

/* --------------------------------------------------------------- riesgo --- */

typedef struct { char key[64]; double weight; int count; } Bucket;

static void bucket_add(Bucket *b, size_t *n, size_t cap, const char *key, double w)
{
    const char *k = (key && *key) ? key : "(sin clasificar)";
    for (size_t i = 0; i < *n; i++)
        if (strcmp(b[i].key, k) == 0) { b[i].weight += w; b[i].count++; return; }
    if (*n >= cap) return;
    snprintf(b[*n].key, sizeof b[*n].key, "%s", k);
    b[*n].weight = w;
    b[*n].count = 1;
    (*n)++;
}

Err pf_print_risk(Arena *a, Db *db, const Portfolio *pf, const char *benchmark)
{
    if (pf->n == 0) { puts("\nSin posiciones: nada que analizar."); return OK; }
    if (pf->n < 2) { puts("\nCon una sola posicion no hay diversificacion que medir."); return OK; }

    char b1[24], b2[24];

    /* Series de rentabilidad de cada posición, alineadas después en cov_build. */
    RetSeries *series = ARENA_ARR(a, RetSeries, pf->n);
    double *w = ARENA_ARR(a, double, pf->n);
    if (!series || !w) return ERR_MEM;

    size_t k = 0;
    size_t *map = ARENA_ARR(a, size_t, pf->n);
    if (!map) return ERR_MEM;

    for (size_t i = 0; i < pf->n; i++) {
        Bar *bars = NULL;
        size_t nb = 0;
        if (db_price_load(db, a, pf->pos[i].instrument_id, 0, pf->as_of, &bars, &nb) != OK
            || nb < 120) {
            LOG_W("%s: sin precios suficientes, queda fuera del analisis de riesgo",
                  pf->pos[i].ticker);
            continue;
        }
        if (ret_build(a, bars, nb, &series[k], NULL) != OK) continue;
        w[k] = pf->pos[i].weight;
        map[k] = i;
        k++;
    }
    if (k < 2) { puts("\nNo hay suficientes posiciones con precios para el analisis."); return OK; }

    /* Renormalizar por si alguna posición quedó fuera. */
    double wsum = 0;
    for (size_t i = 0; i < k; i++) wsum += w[i];
    if (wsum > 0) for (size_t i = 0; i < k; i++) w[i] /= wsum;

    CovMatrix cov;
    TRY(cov_build(a, series, k, true, COV_DEFAULT_LOOKBACK, &cov));

    RiskDecomp rd;
    TRY(cov_risk_decomp(a, &cov, w, &rd));

    hr("RIESGO DE LA CARTERA");
    printf("  Volatilidad anualizada       %s\n", pctf(rd.port_vol, b1, sizeof b1));
    printf("  Si todo se correlacionara    %s   (escenario de crisis, rho=0,8)\n",
           pctf(rd.vol_if_stressed, b2, sizeof b2));
    printf("  Ratio de diversificacion     %6.2f    (1,00 = no diversificas nada)\n",
           rd.diversification_ratio);
    printf("  Posiciones efectivas         %6.2f    de %zu reales\n", rd.effective_n, k);
    printf("  Covarianza: %zu sesiones (de %zu comunes), Ledoit-Wolf %.3f\n",
           cov.obs, cov.obs_available, cov.shrinkage);
    printf("  Matriz semidefinida positiva: %s\n", cov_is_psd(a, &cov) ? "si" : "NO (revisar)");

    /* La tabla que cambia decisiones. */
    hr("DE DONDE VIENE EL RIESGO");
    puts("  El peso dice cuanto dinero tienes; la contribucion, cuanto riesgo aporta.");
    puts("  Cuando no coinciden, la cartera no es lo que parece.\n");
    printf("  %-8s %8s %12s %11s %10s\n",
           "TICKER", "PESO", "CONTRIB.", "VOL.PROPIA", "RATIO");

    /* Orden por contribucion al riesgo, descendente. */
    size_t *ord = ARENA_ARR(a, size_t, k);
    if (!ord) return ERR_MEM;
    for (size_t i = 0; i < k; i++) ord[i] = i;
    for (size_t i = 1; i < k; i++) {
        size_t key = ord[i];
        size_t j = i;
        while (j > 0 && rd.pct[ord[j - 1]] < rd.pct[key]) { ord[j] = ord[j - 1]; j--; }
        ord[j] = key;
    }

    for (size_t r = 0; r < k; r++) {
        size_t i = ord[r];
        double ratio = (w[i] > 0) ? rd.pct[i] / w[i] : NA;
        printf("  %-8s %7.1f%% %11.1f%% %10.1f%% %9.2f\n",
               pf->pos[map[i]].ticker, w[i] * 100.0, rd.pct[i] * 100.0,
               cov.vol[i] * 100.0, ratio);
    }
    (void)benchmark;

    /* Señal de alarma: cuando la contribución supera al peso de forma clara. */
    puts("");
    for (size_t r = 0; r < k; r++) {
        size_t i = ord[r];
        if (w[i] <= 0) continue;
        double ratio = rd.pct[i] / w[i];
        if (ratio > 1.5)
            printf("  !! %s aporta el %.1f%% del riesgo con solo el %.1f%% del dinero (x%.1f)\n",
                   pf->pos[map[i]].ticker, rd.pct[i] * 100.0, w[i] * 100.0, ratio);
    }

    /* Correlaciones más altas: donde está la concentración escondida. */
    hr("CORRELACIONES MAS ALTAS");
    puts("  Dos posiciones muy correlacionadas son, a efectos de riesgo, una sola.\n");
    /* Se copian las correlaciones a un array plano y se van tachando las ya
     * mostradas, en vez de mutar la matriz de covarianzas, que sigue haciendo
     * falta intacta para cualquier calculo posterior. */
    double *rho = ARENA_ARR(a, double, k * k);
    if (!rho) return ERR_MEM;
    for (size_t i = 0; i < k; i++)
        for (size_t j = 0; j < k; j++) {
            double c = cov_corr(&cov, i, j);
            rho[i * k + j] = IS_NA(c) ? -2.0 : c;
        }

    size_t to_show = k * (k - 1) / 2;
    if (to_show > 8) to_show = 8;
    for (size_t shown = 0; shown < to_show; shown++) {
        double best = -1.5;
        size_t bi = 0, bj = 0;
        for (size_t i = 0; i < k; i++)
            for (size_t j = i + 1; j < k; j++)
                if (rho[i * k + j] > best) { best = rho[i * k + j]; bi = i; bj = j; }
        if (best < -1.0) break;
        printf("  %-8s %-8s  %6.2f%s\n",
               pf->pos[map[bi]].ticker, pf->pos[map[bj]].ticker, best,
               best > 0.8 ? "   <-- practicamente la misma apuesta" : "");
        rho[bi * k + bj] = -2.0;
    }

    /* Exposiciones. */
    Bucket sect[32], curr[16];
    size_t ns = 0, nc = 0;
    memset(sect, 0, sizeof sect);
    memset(curr, 0, sizeof curr);
    for (size_t i = 0; i < pf->n; i++) {
        bucket_add(sect, &ns, 32, pf->pos[i].sector, pf->pos[i].weight);
        bucket_add(curr, &nc, 16, pf->pos[i].currency, pf->pos[i].weight);
    }

    hr("EXPOSICION POR SECTOR");
    for (size_t i = 0; i < ns; i++)
        printf("  %-20s %6.1f%%  (%d posiciones)%s\n", sect[i].key,
               sect[i].weight * 100.0, sect[i].count,
               sect[i].weight > 0.25 ? "   <-- por encima del 25%" : "");

    hr("EXPOSICION POR DIVISA");
    for (size_t i = 0; i < nc; i++)
        printf("  %-20s %6.1f%%  (%d posiciones)\n", curr[i].key,
               curr[i].weight * 100.0, curr[i].count);
    puts("\n  El riesgo divisa puede ser un 8-10% de volatilidad anual: comparable al");
    puts("  riesgo bursatil de una accion concreta. Medirlo no es opcional.");

    puts("\nEsto NO es asesoramiento financiero. Las correlaciones historicas");
    puts("subestiman el riesgo de cola: suben hacia 1 justo en las crisis.");
    return OK;
}

void pf_print_tax_year(const TaxYear *t)
{
    char b[24];
    printf("\nRESUMEN FISCAL %d  (criterio FIFO, importes en divisa base)\n", t->year);
    printf("  %-32s %s\n", "Ganancias patrimoniales", eur(t->gains, b, sizeof b));
    printf("  %-32s %s\n", "Perdidas patrimoniales", eur(t->losses, b, sizeof b));
    printf("  %-32s %s   (%d ventas)\n", "SALDO NETO", eur(t->net, b, sizeof b), t->n_sales);
    printf("  %-32s %s\n", "Dividendos brutos", eur(t->dividends_gross, b, sizeof b));
    printf("  %-32s %s\n", "Retenido en origen", eur(t->withheld, b, sizeof b));

    puts("\n  Recordatorios que el sistema NO comprueba por ti:");
    puts("   - Regla de los 2 meses: una perdida no computa si recompras valores");
    puts("     homogeneos dentro de los 2 meses anteriores o posteriores.");
    puts("   - El saldo negativo compensa con rendimientos del capital mobiliario");
    puts("     hasta el 25%, y el remanente se arrastra 4 anios.");
    puts("   - El exceso de retencion sobre el tipo del convenio solo se recupera");
    puts("     reclamandolo al fisco extranjero.");
    puts("\n  Esto NO es asesoramiento fiscal: contrasta con tu asesor y con la");
    puts("  normativa del ejercicio antes de presentar nada.");
}
