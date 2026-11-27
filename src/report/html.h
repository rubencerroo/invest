/* html.h — generación de informes HTML autocontenidos.
 *
 * Un solo fichero .html que se abre con doble clic y funciona sin conexión:
 * CSS y SVG en línea, cero dependencias, cero JavaScript. Eso significa que el
 * informe que guardes hoy seguirá viéndose igual dentro de diez años, que es
 * exactamente lo que se quiere de un registro de decisiones de inversión.
 *
 * Los gráficos son SVG generados a mano. No hace falta una librería para
 * dibujar una línea y unos ejes, y meterla ataría el proyecto a que esa
 * librería siga existiendo. */
#ifndef INVEST_HTML_H
#define INVEST_HTML_H

#include <stdio.h>
#include "../core/date.h"
#include "../core/err.h"

typedef struct {
    FILE *f;
    int   chart_id;
} Html;

Err  html_open(Html *h, const char *path, const char *title);
void html_close(Html *h);

/* Texto con escape de &, <, > y comillas: un nombre de empresa con un '&'
 * rompería el documento entero. */
void html_text(Html *h, const char *s);
void html_raw(Html *h, const char *fmt, ...);

void html_h1(Html *h, const char *fmt, ...);
void html_h2(Html *h, const char *s);
void html_p(Html *h, const char *fmt, ...);
void html_note(Html *h, const char *fmt, ...);     /* aviso destacado */
void html_warn(Html *h, const char *fmt, ...);     /* alerta */

/* Tablas. `align` es una cadena con 'l' o 'r' por columna. */
void html_table_begin(Html *h, const char *const *headers, int ncols,
                      const char *align);
void html_row_begin(Html *h);
void html_cell(Html *h, const char *fmt, ...);
void html_cell_num(Html *h, double v, int decimals, const char *suffix);
void html_cell_pct(Html *h, double v);             /* colorea segun signo */
void html_cell_tag(Html *h, const char *text, const char *kind); /* ok|warn|bad */
void html_row_end(Html *h);
void html_table_end(Html *h);

/* Fichas de dato suelto (las tarjetas de arriba del informe). */
void html_kpi_begin(Html *h);
void html_kpi(Html *h, const char *label, const char *value, const char *note);
void html_kpi_end(Html *h);

/* --- Gráficos SVG --------------------------------------------------------- */

/* Serie temporal. `series2` puede ser NULL (p.ej. la curva del índice). */
void html_line_chart(Html *h, const char *title,
                     const Date *d, const double *y1, const double *y2,
                     size_t n, const char *name1, const char *name2,
                     bool log_scale);

/* Barras horizontales con etiqueta; sirve para pesos y contribuciones. */
void html_bar_chart(Html *h, const char *title,
                    const char *const *labels, const double *values,
                    size_t n, const char *suffix);

/* Barras verticales con signo, para la rentabilidad año a año. */
void html_year_bars(Html *h, const char *title,
                    const int *years, const double *v1, const double *v2,
                    size_t n, const char *name1, const char *name2);

/* Mapa de calor de correlaciones. */
void html_heatmap(Html *h, const char *title, const char *const *labels,
                  const double *m, size_t n);

/* Aviso legal al pie, identico en todos los informes: se declara aqui para que
 * dashboard.c lo comparta con reports.c en vez de duplicar el texto. Un
 * disclaimer duplicado acaba divergiendo, y entonces uno de los dos miente. */
void report_disclaimer(Html *h);

#endif
