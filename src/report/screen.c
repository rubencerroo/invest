#include "screen.h"
#include "../analytics/stats.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *pct(double v, char *b, size_t n)
{
    if (IS_NA(v)) snprintf(b, n, "%6s", "n/d");
    else          snprintf(b, n, "%5.1f%%", v * 100.0);
    return b;
}

static const char *num(double v, char *b, size_t n, const char *suffix)
{
    if (IS_NA(v)) snprintf(b, n, "%6s", "n/d");
    else          snprintf(b, n, "%6.1f%s", v, suffix);
    return b;
}

static const char *score100(double p, char *b, size_t n)
{
    if (IS_NA(p)) snprintf(b, n, "%3s", "--");
    else          snprintf(b, n, "%3d", (int)lround(p * 100.0));
    return b;
}

static void hr(const char *title)
{
    printf("\n== %s ", title);
    for (size_t i = strlen(title) + 4; i < 100; i++) putchar('=');
    putchar('\n');
}

void screen_print(const Universe *u, const FactorScore *fs,
                  const FactorWeights *w, int top, bool explain, Date as_of)
{
    char d[12];
    printf("\nSCREENER — as-of %s\n", as_of ? date_format(as_of, d, sizeof d) : "hoy");
    printf("Pesos: value %.2f · quality %.2f · momentum %.2f · low-vol %.2f · growth %.2f\n",
           w->value, w->quality, w->momentum, w->lowvol, w->growth);
    puts("(fijados a priori por argumento teorico, NO optimizados contra el backtest)");

    hr("UNIVERSO");
    printf("  evaluados: %zu    pasan filtros: %zu    descartados: %zu\n",
           u->n_evaluated, u->n_cand, u->n_rejected);
    for (int r = 1; r < REJ__COUNT; r++)
        if (u->by_reason[r])
            printf("      %-26s %zu\n", universe_reject_name((RejectReason)r), u->by_reason[r]);

    if (u->n_cand == 0) {
        puts("\nNingun candidato. Carga mas tickers con 'invest fetch' y 'invest facts',");
        puts("y asegurate de haber ejecutado 'invest profile' para tener sectores.");
        return;
    }

    /* Índices ordenados por score descendente. */
    size_t n = u->n_cand;
    hr("RANKING");
    printf("  %-4s %-7s %-15s %-5s  %-4s %-4s %-4s %-4s %-4s  %-8s %-7s %s\n",
           "#", "TICKER", "SECTOR", "SCORE", "VAL", "QUA", "MOM", "VOL", "CRE",
           "EV/EBIT", "ROIC", "AVISOS");

    int shown = 0;
    for (int rank = 1; rank <= (int)n && (top <= 0 || shown < top); rank++) {
        size_t i = n;
        for (size_t j = 0; j < n; j++) if (fs[j].rank == rank) { i = j; break; }
        if (i == n) continue;

        const Candidate *c = &u->cand[i];
        const FactorScore *f = &fs[i];
        if (IS_NA(f->composite)) continue;

        char b1[16], b2[16], b3[16], b4[16], b5[16], b6[16], b7[16], b8[16];
        char avisos[80] = "";
        if (IS_NA(f->quality))  strcat(avisos, "SIN-CALIDAD ");
        if (f->veto_quality)    strcat(avisos, "VETO-CALIDAD ");
        if (f->veto_momentum)   strcat(avisos, "aplazar ");
        if (f->flag_accounting) strcat(avisos, "M-Score ");
        if (f->flag_dilution)   strcat(avisos, "dilucion ");

        printf("  %-4d %-7s %-15.15s  %s   %s  %s  %s  %s  %s  %s %s  %s\n",
               rank, c->ticker, sector_name(c->sector),
               score100(f->composite, b1, sizeof b1),
               score100(f->value, b2, sizeof b2),
               score100(f->quality, b3, sizeof b3),
               score100(f->momentum, b4, sizeof b4),
               score100(f->lowvol, b5, sizeof b5),
               score100(f->growth, b6, sizeof b6),
               num(c->ev_ebit, b7, sizeof b7, "x"),
               pct(c->roic, b8, sizeof b8),
               avisos);
        shown++;
    }

    size_t elig = 0;
    for (size_t i = 0; i < n; i++) if (fs[i].eligible) elig++;
    printf("\n  Elegibles: %zu de %zu candidatos.\n", elig, n);
    puts("  Los sub-scores son percentiles DENTRO DEL SECTOR (0-100).");
    puts("  VETO-CALIDAD = calidad en el decil bajo: barata por algo. No entra.");
    puts("  SIN-CALIDAD  = faltan datos para puntuar calidad; sin ella no se puede");
    puts("                 aplicar el veto, asi que tampoco entra.");
    puts("  aplazar      = momentum en el decil bajo: no comprar cuchillos cayendo.");
    puts("  El ranking ordena por score; la ELEGIBILIDAD es lo que filtra de verdad.");

    if (explain) {
        for (int rank = 1; rank <= (top > 0 ? top : 10) && rank <= (int)n; rank++) {
            for (size_t j = 0; j < n; j++)
                if (fs[j].rank == rank) { screen_explain_one(&u->cand[j], &fs[j]); break; }
        }
    }

    hr("REPARTO POR SECTOR");
    for (Sector s = 1; s < SEC__COUNT; s++) {
        size_t k = 0;
        double acc = 0;
        int ka = 0;
        for (size_t i = 0; i < n; i++) {
            if (u->cand[i].sector != s) continue;
            k++;
            if (!IS_NA(fs[i].composite)) { acc += fs[i].composite; ka++; }
        }
        if (k) printf("  %-16s %3zu candidatos   score medio %3d\n",
                      sector_name(s), k, ka ? (int)lround(100.0 * acc / ka) : 0);
    }

    puts("\nEsto NO es asesoramiento financiero ni una recomendacion de compra.");
    puts("Un ranking alto significa que la empresa puntua bien en el modelo, no que");
    puts("vaya a subir. Revisa cada candidato antes de hacer nada.");
}

void screen_explain_one(const Candidate *c, const FactorScore *f)
{
    char b[16], d[12];
    printf("\n  ----------------------------------------------------------------\n");
    printf("  %s — %.40s\n", c->ticker, c->name);
    printf("  %s · capitalizacion %.1f mil M · precio %.2f (%s)\n",
           sector_name(c->sector),
           IS_NA(c->market_cap) ? 0.0 : c->market_cap / 1e9, c->price,
           date_format(c->last_price_date, d, sizeof d));
    printf("  SCORE %s/100   (rank %d, percentil %d)\n",
           score100(f->composite, b, sizeof b), f->rank, f->percentile);

    char v1[16], v2[16], v3[16];
    printf("    VALUE    %s  EV/EBIT %s  FCF yield %s  Sh.yield %s\n",
           score100(f->value, b, sizeof b),
           num(c->ev_ebit, v1, sizeof v1, "x"),
           pct(c->fcf_yield, v2, sizeof v2),
           pct(c->shareholder_yield, v3, sizeof v3));
    printf("    QUALITY  %s  ROIC %s  margen op. %s  F-Score %d/9\n",
           score100(f->quality, b, sizeof b),
           pct(c->roic, v1, sizeof v1),
           pct(c->oper_margin, v2, sizeof v2), c->f_score);
    printf("    MOMENTUM %s  12-1m %s  6-1m %s  del maximo 52s %s\n",
           score100(f->momentum, b, sizeof b),
           pct(c->mom_12_1, v1, sizeof v1),
           pct(c->mom_6_1, v2, sizeof v2),
           pct(c->from_52w_high, v3, sizeof v3));
    printf("    LOW-VOL  %s  volatilidad %s  beta %s  MaxDD %s\n",
           score100(f->lowvol, b, sizeof b),
           pct(c->volatility, v1, sizeof v1),
           num(c->beta, v2, sizeof v2, ""),
           pct(c->max_drawdown_3y, v3, sizeof v3));
    printf("    GROWTH   %s  ventas 5a %s  FCF 5a %s  consistencia %s\n",
           score100(f->growth, b, sizeof b),
           pct(c->revenue_cagr_5, v1, sizeof v1),
           pct(c->fcf_cagr_5, v2, sizeof v2),
           num(c->growth_consistency, v3, sizeof v3, ""));

    printf("    Altman Z %s  M-Score %s  dilucion %s\n",
           num(c->altman_z, v1, sizeof v1, ""),
           num(c->m_score, v2, sizeof v2, ""),
           pct(c->dilution_1y, v3, sizeof v3));

    if (f->veto_quality)
        puts("    >> VETADO: calidad en el decil bajo. Barata por algo.");
    if (f->veto_momentum)
        puts("    >> APLAZAR: momentum en el decil bajo.");
    if (f->flag_accounting)
        puts("    >> M-Score por encima de -1,78: revisar la contabilidad a mano.");
}
