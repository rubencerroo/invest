#include "html.h"
#include "../analytics/stats.h"

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* Paleta sobria y legible en pantalla y en papel. Verde y rojo sólo para el
 * signo del dinero; el resto en grises y un azul de acento. */
static const char *const k_css =
"<style>\n"
":root{--bg:#f7f7f5;--card:#fff;--ink:#1a1a18;--dim:#6b6b66;--line:#e2e2dd;\n"
"      --accent:#2b5d8a;--accent2:#c8873a;--good:#2e7d4f;--bad:#b3392f;}\n"
"*{box-sizing:border-box}\n"
"body{margin:0;padding:32px 24px 64px;background:var(--bg);color:var(--ink);\n"
"     font:15px/1.55 -apple-system,'Segoe UI',Roboto,Helvetica,Arial,sans-serif;}\n"
".wrap{max-width:1180px;margin:0 auto}\n"
"h1{font-size:26px;margin:0 0 4px;font-weight:650;letter-spacing:-.01em}\n"
"h2{font-size:15px;margin:38px 0 12px;text-transform:uppercase;\n"
"   letter-spacing:.08em;color:var(--dim);font-weight:650;\n"
"   border-bottom:1px solid var(--line);padding-bottom:7px}\n"
".sub{color:var(--dim);margin:0 0 20px;font-size:14px}\n"
"p{margin:10px 0}\n"
".note{background:#fff;border-left:3px solid var(--accent);padding:11px 15px;\n"
"      margin:16px 0;color:var(--dim);font-size:14px;border-radius:0 5px 5px 0}\n"
".warn{background:#fff6f4;border-left:3px solid var(--bad);padding:11px 15px;\n"
"      margin:16px 0;font-size:14px;border-radius:0 5px 5px 0}\n"
"table{width:100%;border-collapse:collapse;background:var(--card);\n"
"      border:1px solid var(--line);border-radius:7px;overflow:hidden;\n"
"      font-variant-numeric:tabular-nums;font-size:14px}\n"
"th{background:#f0f0ec;text-align:left;padding:9px 12px;font-weight:600;\n"
"   font-size:12px;text-transform:uppercase;letter-spacing:.05em;color:var(--dim)}\n"
"td{padding:8px 12px;border-top:1px solid var(--line)}\n"
"tbody tr:hover{background:#fafaf8}\n"
".r{text-align:right}\n"
".pos{color:var(--good)}.neg{color:var(--bad)}.dim{color:var(--dim)}\n"
".tag{display:inline-block;padding:1px 8px;border-radius:10px;font-size:12px;\n"
"     font-weight:600}\n"
".tag.ok{background:#e7f3ec;color:var(--good)}\n"
".tag.warn{background:#fdf3e3;color:var(--accent2)}\n"
".tag.bad{background:#fbeae8;color:var(--bad)}\n"
".kpis{display:flex;flex-wrap:wrap;gap:12px;margin:22px 0}\n"
".kpi{background:var(--card);border:1px solid var(--line);border-radius:7px;\n"
"     padding:13px 17px;min-width:158px;flex:1}\n"
".kpi .l{font-size:11px;text-transform:uppercase;letter-spacing:.06em;\n"
"        color:var(--dim);font-weight:600}\n"
".kpi .v{font-size:23px;font-weight:650;margin-top:3px;\n"
"        font-variant-numeric:tabular-nums}\n"
".kpi .n{font-size:12px;color:var(--dim);margin-top:2px}\n"
".chart{background:var(--card);border:1px solid var(--line);border-radius:7px;\n"
"       padding:14px;margin:16px 0}\n"
".chart h3{margin:0 0 8px;font-size:14px;font-weight:600}\n"
"svg{display:block;width:100%;height:auto}\n"
"footer{margin-top:48px;padding-top:18px;border-top:1px solid var(--line);\n"
"       color:var(--dim);font-size:13px}\n"
"@media print{body{background:#fff;padding:0}.chart,table{break-inside:avoid}}\n"
"</style>\n";

Err html_open(Html *h, const char *path, const char *title)
{
    memset(h, 0, sizeof *h);
    h->f = fopen(path, "wb");
    if (!h->f) return err_setf(ERR_IO, "no se puede escribir '%s'", path);

    fprintf(h->f,
        "<!DOCTYPE html>\n<html lang=\"es\">\n<head>\n"
        "<meta charset=\"utf-8\">\n"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
        "<title>%s</title>\n%s</head>\n<body>\n<div class=\"wrap\">\n",
        title, k_css);
    return OK;
}

void html_close(Html *h)
{
    if (!h || !h->f) return;
    fprintf(h->f,
        "<footer>Generado por <strong>invest</strong>. "
        "Esto NO es asesoramiento financiero: es el resultado de un modelo con "
        "supuestos explicitos que debes revisar. El sistema no ejecuta ordenes "
        "ni se conecta a ningun broker.</footer>\n"
        "</div>\n</body>\n</html>\n");
    fclose(h->f);
    h->f = NULL;
}

void html_text(Html *h, const char *s)
{
    if (!s) return;
    for (; *s; s++) {
        switch (*s) {
        case '&':  fputs("&amp;", h->f); break;
        case '<':  fputs("&lt;", h->f); break;
        case '>':  fputs("&gt;", h->f); break;
        case '"':  fputs("&quot;", h->f); break;
        default:   fputc(*s, h->f);
        }
    }
}

void html_raw(Html *h, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(h->f, fmt, ap);
    va_end(ap);
}

static void vtag(Html *h, const char *open, const char *close,
                 const char *fmt, va_list ap)
{
    char buf[2048];
    vsnprintf(buf, sizeof buf, fmt, ap);
    fputs(open, h->f);
    html_text(h, buf);
    fputs(close, h->f);
}

void html_h1(Html *h, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vtag(h, "<h1>", "</h1>\n", fmt, ap); va_end(ap);
}

void html_h2(Html *h, const char *s)
{
    fputs("<h2>", h->f); html_text(h, s); fputs("</h2>\n", h->f);
}

void html_p(Html *h, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vtag(h, "<p>", "</p>\n", fmt, ap); va_end(ap);
}

void html_note(Html *h, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    vtag(h, "<div class=\"note\">", "</div>\n", fmt, ap); va_end(ap);
}

void html_warn(Html *h, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    vtag(h, "<div class=\"warn\">", "</div>\n", fmt, ap); va_end(ap);
}

/* --------------------------------------------------------------- tablas --- */

static char g_align[64];
static int  g_col;

void html_table_begin(Html *h, const char *const *headers, int ncols, const char *align)
{
    snprintf(g_align, sizeof g_align, "%s", align ? align : "");
    fputs("<table><thead><tr>", h->f);
    for (int i = 0; i < ncols; i++) {
        bool right = align && align[i] == 'r';
        fprintf(h->f, "<th%s>", right ? " class=\"r\"" : "");
        html_text(h, headers[i]);
        fputs("</th>", h->f);
    }
    fputs("</tr></thead><tbody>\n", h->f);
}

void html_row_begin(Html *h) { fputs("<tr>", h->f); g_col = 0; }
void html_row_end(Html *h)   { fputs("</tr>\n", h->f); }
void html_table_end(Html *h) { fputs("</tbody></table>\n", h->f); }

static const char *cell_class(void)
{
    return (g_align[g_col] == 'r') ? " class=\"r\"" : "";
}

void html_cell(Html *h, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(h->f, "<td%s>", cell_class());
    html_text(h, buf);
    fputs("</td>", h->f);
    g_col++;
}

void html_cell_num(Html *h, double v, int decimals, const char *suffix)
{
    fprintf(h->f, "<td%s>", cell_class());
    if (IS_NA(v)) fputs("<span class=\"dim\">n/d</span>", h->f);
    else fprintf(h->f, "%.*f%s", decimals, v, suffix ? suffix : "");
    fputs("</td>", h->f);
    g_col++;
}

void html_cell_pct(Html *h, double v)
{
    fprintf(h->f, "<td%s>", cell_class());
    if (IS_NA(v)) fputs("<span class=\"dim\">n/d</span>", h->f);
    else fprintf(h->f, "<span class=\"%s\">%.2f%%</span>",
                 v < 0 ? "neg" : (v > 0 ? "pos" : ""), v * 100.0);
    fputs("</td>", h->f);
    g_col++;
}

void html_cell_tag(Html *h, const char *text, const char *kind)
{
    fprintf(h->f, "<td%s>", cell_class());
    if (text && *text) {
        fprintf(h->f, "<span class=\"tag %s\">", kind ? kind : "ok");
        html_text(h, text);
        fputs("</span>", h->f);
    }
    fputs("</td>", h->f);
    g_col++;
}

void html_kpi_begin(Html *h) { fputs("<div class=\"kpis\">\n", h->f); }
void html_kpi_end(Html *h)   { fputs("</div>\n", h->f); }

void html_kpi(Html *h, const char *label, const char *value, const char *note)
{
    fputs("<div class=\"kpi\"><div class=\"l\">", h->f);
    html_text(h, label);
    fputs("</div><div class=\"v\">", h->f);
    html_text(h, value);
    fputs("</div>", h->f);
    if (note && *note) {
        fputs("<div class=\"n\">", h->f);
        html_text(h, note);
        fputs("</div>", h->f);
    }
    fputs("</div>\n", h->f);
}

/* -------------------------------------------------------------- graficos --- */

#define CW 1120        /* ancho del lienzo SVG */
#define CH 300
#define ML 62          /* margenes */
#define MR 14
#define MT 14
#define MB 30

/* El viewBox define el sistema de coordenadas Y la proporcion con la que el
 * SVG se estira al 100% del ancho disponible. Un grafico cuyo contenido ocupe
 * 300 px dentro de un lienzo de 1120 sale diminuto en una esquina, asi que
 * cada tipo de grafico declara su ancho real. */
static void chart_open_wh(Html *h, const char *title, int width, int height)
{
    fputs("<div class=\"chart\">", h->f);
    if (title && *title) {
        fputs("<h3>", h->f);
        html_text(h, title);
        fputs("</h3>", h->f);
    }
    fprintf(h->f, "<svg viewBox=\"0 0 %d %d\" xmlns=\"http://www.w3.org/2000/svg\" "
                  "font-family=\"-apple-system,Segoe UI,Roboto,sans-serif\" font-size=\"11\">\n",
            width, height);
}

static void chart_open(Html *h, const char *title, int height)
{
    chart_open_wh(h, title, CW, height);
}

static void chart_close(Html *h)
{
    fputs("</svg></div>\n", h->f);
}

/* Elige un paso "redondo" para la rejilla: 1, 2, 2.5 o 5 por década. */
static double nice_step(double range, int target)
{
    if (range <= 0 || target <= 0) return 1;
    double raw = range / target;
    double mag = pow(10, floor(log10(raw)));
    double n = raw / mag;
    if (n < 1.5) n = 1;
    else if (n < 3) n = 2;
    else if (n < 7) n = 5;
    else n = 10;
    return n * mag;
}

void html_line_chart(Html *h, const char *title,
                     const Date *d, const double *y1, const double *y2,
                     size_t n, const char *name1, const char *name2,
                     bool log_scale)
{
    if (n < 2) return;
    chart_open(h, title, CH);

    double lo = 1e300, hi = -1e300;
    for (size_t i = 0; i < n; i++) {
        if (!IS_NA(y1[i])) { if (y1[i] < lo) lo = y1[i]; if (y1[i] > hi) hi = y1[i]; }
        if (y2 && !IS_NA(y2[i])) { if (y2[i] < lo) lo = y2[i]; if (y2[i] > hi) hi = y2[i]; }
    }
    if (lo > hi) { chart_close(h); return; }
    if (log_scale && lo <= 0) log_scale = false;

    double vlo = log_scale ? log10(lo) : lo;
    double vhi = log_scale ? log10(hi) : hi;
    double pad = (vhi - vlo) * 0.06;
    if (pad <= 0) pad = fabs(vhi) * 0.06 + 1e-9;
    vlo -= pad; vhi += pad;

    double pw = CW - ML - MR, ph = CH - MT - MB;

    /* Rejilla y etiquetas del eje Y. */
    double step = nice_step(vhi - vlo, 5);
    for (double v = ceil(vlo / step) * step; v <= vhi; v += step) {
        double yy = MT + ph * (1.0 - (v - vlo) / (vhi - vlo));
        fprintf(h->f, "<line x1=\"%d\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" "
                      "stroke=\"#e2e2dd\"/>\n", ML, yy, (double)(ML + pw), yy);
        double shown = log_scale ? pow(10, v) : v;
        fprintf(h->f, "<text x=\"%d\" y=\"%.1f\" text-anchor=\"end\" fill=\"#6b6b66\">",
                ML - 7, yy + 3.5);
        if (fabs(shown) >= 1e6)      fprintf(h->f, "%.1fM", shown / 1e6);
        else if (fabs(shown) >= 1e3) fprintf(h->f, "%.0fk", shown / 1e3);
        else                          fprintf(h->f, "%.2f", shown);
        fputs("</text>\n", h->f);
    }

    /* Etiquetas del eje X: unas pocas fechas repartidas. */
    int nticks = 6;
    for (int t = 0; t <= nticks; t++) {
        size_t i = (size_t)((double)t / nticks * (double)(n - 1));
        double xx = ML + pw * (double)i / (double)(n - 1);
        char buf[12];
        date_format(d[i], buf, sizeof buf);
        buf[7] = '\0';                            /* AAAA-MM basta */
        fprintf(h->f, "<text x=\"%.1f\" y=\"%d\" text-anchor=\"middle\" "
                      "fill=\"#6b6b66\">%s</text>\n", xx, CH - 9, buf);
    }

    /* Las dos series. */
    const double *ys[2] = { y1, y2 };
    const char *cols[2] = { "#2b5d8a", "#c8873a" };
    for (int s = 0; s < 2; s++) {
        if (!ys[s]) continue;
        fprintf(h->f, "<path fill=\"none\" stroke=\"%s\" stroke-width=\"1.7\" "
                      "stroke-linejoin=\"round\" d=\"", cols[s]);
        bool started = false;
        for (size_t i = 0; i < n; i++) {
            double v = ys[s][i];
            if (IS_NA(v) || (log_scale && v <= 0)) continue;
            double vv = log_scale ? log10(v) : v;
            double xx = ML + pw * (double)i / (double)(n - 1);
            double yy = MT + ph * (1.0 - (vv - vlo) / (vhi - vlo));
            fprintf(h->f, "%c%.1f %.1f ", started ? 'L' : 'M', xx, yy);
            started = true;
        }
        fputs("\"/>\n", h->f);
    }

    /* Leyenda. */
    int lx = ML + 8;
    const char *names[2] = { name1, name2 };
    for (int s = 0; s < 2; s++) {
        if (!ys[s] || !names[s]) continue;
        fprintf(h->f, "<rect x=\"%d\" y=\"%d\" width=\"11\" height=\"3\" fill=\"%s\"/>"
                      "<text x=\"%d\" y=\"%d\" fill=\"#1a1a18\">%s</text>\n",
                lx, MT + 6, cols[s], lx + 16, MT + 10, names[s]);
        lx += 16 + (int)strlen(names[s]) * 7 + 22;
    }
    chart_close(h);
}

void html_bar_chart(Html *h, const char *title, const char *const *labels,
                    const double *values, size_t n, const char *suffix)
{
    if (n == 0) return;
    int row = 23;
    int height = MT + (int)n * row + 16;
    chart_open(h, title, height);

    double hi = 0;
    for (size_t i = 0; i < n; i++)
        if (!IS_NA(values[i]) && fabs(values[i]) > hi) hi = fabs(values[i]);
    if (hi <= 0) { chart_close(h); return; }

    double x0 = 128, pw = CW - x0 - 70;
    for (size_t i = 0; i < n; i++) {
        double y = MT + (double)i * row;
        fprintf(h->f, "<text x=\"%.0f\" y=\"%.1f\" text-anchor=\"end\" "
                      "fill=\"#1a1a18\">", x0 - 9, y + 13);
        html_text(h, labels[i]);
        fputs("</text>\n", h->f);
        if (IS_NA(values[i])) continue;

        double w = pw * fabs(values[i]) / hi;
        fprintf(h->f, "<rect x=\"%.0f\" y=\"%.1f\" width=\"%.1f\" height=\"13\" "
                      "rx=\"2\" fill=\"%s\"/>\n", x0, y + 3, w,
                values[i] < 0 ? "#b3392f" : "#2b5d8a");
        fprintf(h->f, "<text x=\"%.1f\" y=\"%.1f\" fill=\"#6b6b66\">%.1f%s</text>\n",
                x0 + w + 7, y + 13, values[i], suffix ? suffix : "");
    }
    chart_close(h);
}

void html_year_bars(Html *h, const char *title, const int *years,
                    const double *v1, const double *v2, size_t n,
                    const char *name1, const char *name2)
{
    if (n == 0) return;
    int height = 240;
    chart_open(h, title, height);

    double hi = 0;
    for (size_t i = 0; i < n; i++) {
        if (!IS_NA(v1[i]) && fabs(v1[i]) > hi) hi = fabs(v1[i]);
        if (v2 && !IS_NA(v2[i]) && fabs(v2[i]) > hi) hi = fabs(v2[i]);
    }
    if (hi <= 0) { chart_close(h); return; }
    hi *= 1.15;

    double ph = height - MT - MB;
    double zero = MT + ph / 2;
    double pw = CW - ML - MR;
    double slot = pw / (double)n;
    double bw = slot * (v2 ? 0.33 : 0.55);

    fprintf(h->f, "<line x1=\"%d\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" "
                  "stroke=\"#c9c9c2\"/>\n", ML, zero, (double)(ML + pw), zero);

    for (size_t i = 0; i < n; i++) {
        double cx = ML + slot * ((double)i + 0.5);
        const double *vv[2] = { v1, v2 };
        const char *cols[2] = { "#2b5d8a", "#b9b9b2" };
        for (int s = 0; s < 2; s++) {
            if (!vv[s] || IS_NA(vv[s][i])) continue;
            double v = vv[s][i];
            double hgt = ph / 2 * fabs(v) / hi;
            double x = v2 ? cx - bw * (s == 0 ? 1.02 : -0.02) : cx - bw / 2;
            double y = v >= 0 ? zero - hgt : zero;
            fprintf(h->f, "<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" "
                          "fill=\"%s\"/>\n", x, y, bw, hgt,
                    s == 0 ? (v < 0 ? "#b3392f" : cols[0]) : cols[1]);
        }
        fprintf(h->f, "<text x=\"%.1f\" y=\"%d\" text-anchor=\"middle\" "
                      "fill=\"#6b6b66\">%d</text>\n", cx, height - 9, years[i]);
    }

    int lx = ML + 8;
    const char *names[2] = { name1, name2 };
    const char *cols[2] = { "#2b5d8a", "#b9b9b2" };
    for (int s = 0; s < 2; s++) {
        if (!names[s] || (s == 1 && !v2)) continue;
        fprintf(h->f, "<rect x=\"%d\" y=\"%d\" width=\"11\" height=\"9\" fill=\"%s\"/>"
                      "<text x=\"%d\" y=\"%d\" fill=\"#1a1a18\">%s</text>\n",
                lx, MT, cols[s], lx + 16, MT + 9, names[s]);
        lx += 16 + (int)strlen(names[s]) * 7 + 22;
    }
    chart_close(h);
}

void html_heatmap(Html *h, const char *title, const char *const *labels,
                  const double *m, size_t n)
{
    if (n < 2) return;
    int cell = n <= 12 ? 46 : (n <= 20 ? 32 : 20);
    int pad = 96;
    int size = pad + (int)n * cell + 14;
    /* Cuadrado y con el ancho justo: asi la matriz llena el espacio en vez de
     * quedarse encogida en una esquina. */
    chart_open_wh(h, title, size, size);

    for (size_t i = 0; i < n; i++) {
        for (size_t j = 0; j < n; j++) {
            double v = m[i * n + j];
            double x = pad + (double)j * cell, y = pad + (double)i * cell;
            int r, g, b;
            if (IS_NA(v)) { r = g = b = 235; }
            else if (v >= 0) {
                /* Azul cuanto mas correlacionado. */
                double t = v > 1 ? 1 : v;
                r = (int)(247 - 190 * t); g = (int)(247 - 155 * t); b = (int)(245 - 100 * t);
            } else {
                double t = -v > 1 ? 1 : -v;
                r = (int)(247 - 20 * t); g = (int)(247 - 130 * t); b = (int)(245 - 140 * t);
            }
            fprintf(h->f, "<rect x=\"%.0f\" y=\"%.0f\" width=\"%d\" height=\"%d\" "
                          "fill=\"rgb(%d,%d,%d)\" stroke=\"#fff\"/>\n",
                    x, y, cell, cell, r, g, b);
            if (cell >= 28 && !IS_NA(v))
                fprintf(h->f, "<text x=\"%.0f\" y=\"%.0f\" text-anchor=\"middle\" "
                              "fill=\"%s\" font-size=\"10\">%.2f</text>\n",
                        x + cell / 2.0, y + cell / 2.0 + 3.5,
                        fabs(v) > 0.6 ? "#fff" : "#3a3a36", v);
        }
    }
    for (size_t i = 0; i < n; i++) {
        fprintf(h->f, "<text x=\"%d\" y=\"%.0f\" text-anchor=\"end\" fill=\"#1a1a18\">",
                pad - 7, pad + (double)i * cell + cell / 2.0 + 3.5);
        html_text(h, labels[i]);
        fputs("</text>\n", h->f);
        /* Cabecera girada: con 20 tickers no cabe horizontal. */
        fprintf(h->f, "<text transform=\"translate(%.0f,%d) rotate(-60)\" "
                      "fill=\"#1a1a18\">", pad + (double)i * cell + cell / 2.0 + 3.5, pad - 7);
        html_text(h, labels[i]);
        fputs("</text>\n", h->f);
    }
    chart_close(h);
}
