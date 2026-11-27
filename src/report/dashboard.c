/* dashboard.c — la página única: qué hacer con lo que tengo y qué comprar.
 *
 * Por qué el informe HTML es la interfaz principal y no la ventana nativa:
 *
 * Win32 sabe hacer tablas y botones. No sabe hacer tipografía, espaciado ni
 * jerarquía visual sin dibujarlo todo a mano, y una aplicación de decisiones
 * que se lee mal es una aplicación que no se usa. El navegador hace eso bien y
 * ya está instalado. Así que el .exe calcula y esta página presenta.
 *
 * La página es un solo fichero sin JavaScript ni conexión: se guarda, se
 * archiva y dentro de diez años se sigue viendo igual. Para un registro de
 * decisiones de inversión eso no es un detalle. */

#include "reports.h"
#include "../analytics/stats.h"
#include "../core/money.h"
#include "../model/plan.h"
#include "html.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *verdict_tag(HoldVerdict v)
{
    switch (v) {
    case HOLD_ADD:   return "ok";
    case HOLD_SELL:  return "bad";
    case HOLD_TRIM:
    case HOLD_WATCH: return "warn";
    default:         return "";
    }
}

static const char *advice_tag(AdviceKind k)
{
    switch (k) {
    case ADV_BUY: case ADV_ADD:    return "ok";
    case ADV_SELL: case ADV_AVOID: return "bad";
    case ADV_TRIM: case ADV_WATCH: return "warn";
    default:                       return "";
    }
}

static void reasons(Html *h, const char (*pros)[240], int n_pros,
                    const char (*cons)[240], int n_cons)
{
    if (n_pros == 0 && n_cons == 0) return;
    html_raw(h, "<div class=\"pc\">");
    if (n_pros > 0) {
        html_raw(h, "<div class=\"col\"><h4>A favor</h4><ul class=\"pro\">");
        for (int i = 0; i < n_pros; i++) {
            html_raw(h, "<li>"); html_text(h, pros[i]); html_raw(h, "</li>");
        }
        html_raw(h, "</ul></div>");
    }
    if (n_cons > 0) {
        html_raw(h, "<div class=\"col\"><h4>En contra</h4><ul class=\"con\">");
        for (int i = 0; i < n_cons; i++) {
            html_raw(h, "<li>"); html_text(h, cons[i]); html_raw(h, "</li>");
        }
        html_raw(h, "</ul></div>");
    }
    html_raw(h, "</div>");
}

/* Barra de un dato contra su referencia. Un número suelto no dice nada; una
 * barra al lado de otra se lee sin pensar. */
static void bar_row(Html *h, const char *label, double value_pct,
                    const char *value_text, const char *tone)
{
    int w = (int)(value_pct * 100.0 + 0.5);
    if (w < 0) w = 0;
    if (w > 100) w = 100;
    html_raw(h, "<div class=\"bar\"><span class=\"bl\">%s</span>"
                "<span class=\"bt\"><i style=\"width:%d%%;background:%s\"></i></span>"
                "<span class=\"bv\">%s</span></div>",
             label, w, tone, value_text);
}

static void dash_css(Html *h)
{
    html_raw(h, "<style>"
      ":root{--ok:#146b3f;--bad:#a32a22;--warn:#8a5712;--line:#e6e6e2;--dim:#6b6b66}"
      ".lead{font-size:19px;line-height:1.5;margin:6px 0 22px;max-width:60ch}"
      ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(230px,1fr));"
      "gap:12px;margin:18px 0}"
      ".box{background:#fff;border:1px solid var(--line);border-radius:10px;padding:16px 18px}"
      ".box .n{font-size:26px;font-weight:600;letter-spacing:-.02em}"
      ".box .l{font-size:11px;letter-spacing:.09em;text-transform:uppercase;color:var(--dim)}"
      ".box .s{font-size:12.5px;color:var(--dim);margin-top:3px}"
      ".card{background:#fff;border:1px solid var(--line);border-radius:10px;"
      "padding:18px 22px;margin:14px 0}"
      ".card.hi{border-left:4px solid var(--ok)}"
      ".card.lo{border-left:4px solid var(--bad)}"
      ".card.mid{border-left:4px solid var(--warn)}"
      ".card h3{margin:0;font-size:18px}"
      ".card .meta{color:var(--dim);font-size:13px;margin:3px 0 10px}"
      ".card .say{font-size:15.5px;line-height:1.45;margin:10px 0 14px}"
      ".order{display:inline-block;background:#f3f6f4;border:1px solid #d8e2db;"
      "border-radius:8px;padding:9px 14px;font-size:15px;margin:2px 0 12px}"
      ".order b{font-size:17px}"
      ".pc{display:flex;gap:28px;flex-wrap:wrap;margin-top:6px}"
      ".pc .col{flex:1 1 320px}"
      ".pc h4{font-size:11px;letter-spacing:.09em;text-transform:uppercase;"
      "color:var(--dim);margin:0 0 4px}"
      ".pc ul{margin:0;padding-left:18px;font-size:14px;line-height:1.5}"
      ".pc li{margin:6px 0}"
      ".pro li::marker{color:var(--ok)}.con li::marker{color:var(--bad)}"
      ".bar{display:flex;align-items:center;gap:10px;margin:4px 0;font-size:13px}"
      ".bl{width:150px;color:var(--dim)}"
      ".bt{flex:0 0 180px;height:8px;background:#ededea;border-radius:4px;overflow:hidden}"
      ".bt i{display:block;height:100%%}"
      ".bv{font-variant-numeric:tabular-nums}"
      ".how{font-size:12.5px;color:var(--dim);border-top:1px solid var(--line);"
      "margin-top:14px;padding-top:10px}"
      ".step{float:right;width:30px;height:30px;border-radius:50%%;background:var(--ok);"
      "color:#fff;font-weight:600;text-align:center;line-height:30px;font-size:15px}"
      ".ord{width:auto;min-width:340px;margin:10px 0;font-size:14px}"
      ".ord td{padding:5px 14px 5px 0;border:0}"
      ".ord .r{text-align:right;font-variant-numeric:tabular-nums}"
      ".ord .tot td{border-top:1px solid var(--line);font-weight:600;font-size:15.5px}"
      ".sec{margin:38px 0 6px;font-size:13px;letter-spacing:.10em;"
      "text-transform:uppercase;color:var(--dim)}"
      "</style>\n");
}

Err report_dashboard_html(Arena *a, const HoldingsReview *hr,
                          const AdviceReport *ar, const PurchasePlan *pp,
                          Cents cash, const char *path)
{
    (void)a;
    Html h;
    TRY(html_open(&h, path, "Que hacer con mi dinero"));
    dash_css(&h);

    char m1[48], m2[48];
    char mb[4][48];

    html_h1(&h, "Que hacer con mi dinero");

    /* --- Lo primero: una frase que resuma la situación --- */
    if (hr && hr->n > 0)
        html_raw(&h, "<p class=\"lead\">%s</p>\n", hr->headline);
    else
        html_raw(&h, "<p class=\"lead\">Todavia no tienes nada registrado, asi que "
                     "esto son ideas de entrada, no ajustes de una cartera.</p>\n");

    /* --- Los números que importan, arriba --- */
    html_raw(&h, "<div class=\"grid\">");
    if (hr) {
        html_raw(&h, "<div class=\"box\"><div class=\"l\">Tienes invertido</div>"
                     "<div class=\"n\">%s EUR</div><div class=\"s\">%zu posicion%s</div></div>",
                 money_format(hr->invested, m1, sizeof m1), hr->n,
                 hr->n == 1 ? "" : "es");
        if (!IS_NA(hr->total_unrealized_pct))
            html_raw(&h, "<div class=\"box\"><div class=\"l\">Resultado</div>"
                         "<div class=\"n\" style=\"color:%s\">%+.1f%%</div>"
                         "<div class=\"s\">sin vender nada</div></div>",
                     hr->total_unrealized_pct >= 0 ? "var(--ok)" : "var(--bad)",
                     hr->total_unrealized_pct * 100.0);
    }
    html_raw(&h, "<div class=\"box\"><div class=\"l\">Dinero a invertir</div>"
                 "<div class=\"n\">%s EUR</div><div class=\"s\">%s</div></div>",
             money_format(cash, m2, sizeof m2),
             cash > 0 ? "lo que has indicado" : "no has indicado ninguno");
    if (ar)
        html_raw(&h, "<div class=\"box\"><div class=\"l\">Ideas de compra</div>"
                     "<div class=\"n\">%zu</div><div class=\"s\">de 539 instrumentos "
                     "analizados</div></div>", ar->n_buy + ar->n_add);
    html_raw(&h, "</div>\n");

    /* --- EL PLAN: lo primero que se ve, porque es lo que se ha venido a ver --- */
    if (pp && pp->n_orders > 0) {
        html_h2(&h, "Tu plan de compra");
        html_raw(&h, "<p class=\"lead\">%s</p>\n", pp->headline);

        for (int i = 0; i < pp->n_orders; i++) {
            const PlanOrder *o = &pp->order[i];
            html_raw(&h, "<div class=\"card hi\">");
            html_raw(&h, "<div class=\"step\">%d</div>", o->order);
            html_raw(&h, "<h3>Compra <b>%s EUR</b> de ",
                     money_format(o->amount, m1, sizeof m1));
            html_text(&h, o->ticker);
            html_raw(&h, "</h3><div class=\"meta\">");
            html_text(&h, o->name);
            html_raw(&h, "</div>");
            html_raw(&h, "<table class=\"ord\">"
                         "<tr><td>Titulos</td><td class=\"r\">%.0f</td></tr>"
                         "<tr><td>Precio por titulo</td><td class=\"r\">%s EUR</td></tr>"
                         "<tr><td>Importe</td><td class=\"r\">%s EUR</td></tr>"
                         "<tr><td>Comision estimada</td><td class=\"r\">%s EUR "
                         "(%.2f%%)</td></tr>"
                         "<tr class=\"tot\"><td>Sale de tu cuenta</td>"
                         "<td class=\"r\">%s EUR</td></tr>"
                         "<tr><td>Donde</td><td class=\"r\">%s, en %s</td></tr>"
                         "</table>",
                     /* Un buffer POR ARGUMENTO. money_format devuelve el
                      * puntero que se le pasa, asi que reutilizar m1 en la
                      * misma llamada hacia que todas las cifras acabaran
                      * mostrando la ultima: la comision salia 16,46 EUR. */
                     o->qty, money_format(o->price, mb[0], sizeof mb[0]),
                     money_format(o->amount, mb[1], sizeof mb[1]),
                     money_format(o->commission, mb[2], sizeof mb[2]),
                     o->commission_pct * 100.0,
                     money_format(o->total, mb[3], sizeof mb[3]),
                     o->market, o->currency);
            html_raw(&h, "<div class=\"how\">");
            html_text(&h, o->why);
            html_raw(&h, "</div></div>\n");
        }

        html_raw(&h, "<div class=\"card\"><h3>Cuando y como</h3>"
                     "<div style=\"white-space:pre-line;font-size:14.5px;"
                     "line-height:1.55\">");
        html_text(&h, pp->when);
        html_raw(&h, "</div></div>\n");

        if (pp->n_later > 0) {
            html_h2(&h, "Para la siguiente aportacion");
            html_p(&h, "En este orden. No hace falta buscar ideas nuevas cada vez: seguir "
                       "la lista es mas barato y sale mejor que perseguir la idea del mes.");
            static const char *lh[] = { "Ticker", "Que es", "Por que hoy no" };
            html_table_begin(&h, lh, 3, "lll");
            for (int i = 0; i < pp->n_later; i++) {
                html_row_begin(&h);
                html_cell(&h, "%s", pp->later[i].ticker);
                html_cell(&h, "%s", pp->later[i].name);
                html_cell(&h, "%s", pp->later[i].why);
                html_row_end(&h);
            }
            html_table_end(&h);
        }
        for (int i = 0; i < pp->n_notes; i++) html_note(&h, "%s", pp->notes[i]);
    } else if (pp && cash > 0) {
        html_h2(&h, "Tu plan de compra");
        html_warn(&h, "%s", pp->headline);
    }

    /* --- Lo que hay que saber, antes de cualquier orden --- */
    if (hr && hr->n_notes > 0) {
        html_h2(&h, "Lo primero");
        for (int i = 0; i < hr->n_notes; i++) html_note(&h, "%s", hr->notes[i]);
    }

    /* --- 1. Lo que ya tienes --- */
    if (hr && hr->n > 0) {
        html_h2(&h, "Lo que ya tienes");
        html_p(&h, "Cada posicion, con lo que el sistema ha podido mirar de ella y lo que "
                   "te costaria deshacerla.");

        for (size_t i = 0; i < hr->n; i++) {
            const Holding *p = &hr->item[i];
            const char *cls = p->verdict == HOLD_ADD ? "hi"
                            : p->verdict == HOLD_SELL ? "lo"
                            : (p->verdict == HOLD_TRIM || p->verdict == HOLD_WATCH)
                              ? "mid" : "";
            html_raw(&h, "<div class=\"card %s\">", cls);
            html_raw(&h, "<span class=\"tag %s\">", verdict_tag(p->verdict));
            html_text(&h, hold_verdict_name(p->verdict));
            html_raw(&h, "</span>");
            html_raw(&h, "<h3>");
            html_text(&h, p->ticker);
            html_raw(&h, "</h3>");
            html_raw(&h, "<div class=\"meta\">");
            html_text(&h, p->name);
            html_raw(&h, "</div>");
            html_raw(&h, "<div class=\"say\">");
            html_text(&h, p->headline);
            html_raw(&h, "</div>");

            if (p->amount_action > 0)
                html_raw(&h, "<div class=\"order\">Comprar <b>%.0f</b> mas a %s = "
                             "<b>%s EUR</b></div>",
                         p->qty_action, money_format(p->price, m1, sizeof m1),
                         money_format(p->amount_action, m2, sizeof m2));

            reasons(&h, p->pros, p->n_pros, p->cons, p->n_cons);

            html_raw(&h, "<div style=\"margin-top:14px\">");
            if (!IS_NA(p->gain_pct))
                bar_row(&h, "Tu ganancia", fabs(p->gain_pct) / 1.0,
                        (snprintf(m1, sizeof m1, "%+.1f%%", p->gain_pct * 100.0), m1),
                        p->gain_pct >= 0 ? "var(--ok)" : "var(--bad)");
            if (!IS_NA(p->ret_12m))
                bar_row(&h, "12 meses", fabs(p->ret_12m),
                        (snprintf(m1, sizeof m1, "%+.1f%%", p->ret_12m * 100.0), m1),
                        p->ret_12m >= 0 ? "var(--ok)" : "var(--bad)");
            if (!IS_NA(p->volatility))
                bar_row(&h, "Volatilidad", p->volatility / 0.60,
                        (snprintf(m1, sizeof m1, "%.0f%%", p->volatility * 100.0), m1),
                        p->volatility > 0.35 ? "var(--bad)" : "var(--warn)");
            if (!IS_NA(p->max_dd))
                bar_row(&h, "Peor caida (3 anios)", fabs(p->max_dd),
                        (snprintf(m1, sizeof m1, "%.0f%%", p->max_dd * 100.0), m1),
                        "var(--bad)");
            bar_row(&h, "Peso en tu cartera", p->weight,
                    (snprintf(m1, sizeof m1, "%.1f%%", p->weight * 100.0), m1),
                    p->weight > 0.30 ? "var(--bad)" : "var(--ok)");
            html_raw(&h, "</div>");

            html_raw(&h, "<div class=\"how\">Valor %s EUR &middot; impuesto si vendes "
                         "%s EUR<br>Juzgado con: ",
                     money_format(p->market_value, m1, sizeof m1),
                     money_format(p->tax_if_sold, m2, sizeof m2));
            html_text(&h, p->judged_on);
            html_raw(&h, "</div></div>\n");
        }
    }

    /* --- 2. Qué comprar además --- */
    if (ar) {
        html_h2(&h, "Que comprar ademas");

        if (ar->has_core) {
            for (size_t i = 0; i < ar->core.n; i++) {
                const CoreFund *f = &ar->core.fund[i];
                if (!f->recommended) continue;
                html_raw(&h, "<div class=\"card hi\">");
                html_raw(&h, "<span class=\"tag ok\">EL NUCLEO</span>");
                html_raw(&h, "<h3>");
                html_text(&h, f->ticker);
                html_raw(&h, "</h3><div class=\"meta\">");
                html_text(&h, f->name);
                html_raw(&h, "</div><div class=\"say\">");
                html_text(&h, f->headline);
                html_raw(&h, "</div>");
                if (f->amount > 0)
                    html_raw(&h, "<div class=\"order\">Comprar <b>%.0f</b> "
                                 "participaciones a %s = <b>%s EUR</b></div>",
                             f->qty, money_format(f->price, m1, sizeof m1),
                             money_format(f->amount, m2, sizeof m2));
                /* Los motivos del nucleo vienen en arrays de 220, no de 240:
                 * se copian a un buffer del tamano que espera `reasons`. */
                {
                    char pr[CORE_MAX_REASONS][240], cn[CORE_MAX_REASONS][240];
                    for (int j = 0; j < f->n_pros; j++)
                        snprintf(pr[j], sizeof pr[0], "%s", f->pros[j]);
                    for (int j = 0; j < f->n_cons; j++)
                        snprintf(cn[j], sizeof cn[0], "%s", f->cons[j]);
                    reasons(&h, pr, f->n_pros, cn, f->n_cons);
                }
                html_raw(&h, "</div>\n");
            }
        }

        html_raw(&h, "<div class=\"sec\">Acciones sueltas, por conviccion</div>\n");
        for (size_t i = 0; i < ar->n; i++) {
            const Advice *ad = &ar->item[i];
            if (ad->kind != ADV_BUY && ad->kind != ADV_ADD) continue;
            html_raw(&h, "<div class=\"card hi\">");
            html_raw(&h, "<span class=\"tag %s\">", advice_tag(ad->kind));
            html_text(&h, advice_kind_name(ad->kind));
            html_raw(&h, "</span><h3>");
            html_text(&h, ad->ticker);
            html_raw(&h, "</h3><div class=\"meta\">");
            html_text(&h, ad->name);
            html_raw(&h, " &middot; %s &middot; conviccion %d/100</div>",
                     ad->sector[0] ? ad->sector : "sin sector", ad->conviction);
            html_raw(&h, "<div class=\"say\">");
            html_text(&h, ad->headline);
            html_raw(&h, "</div>");
            if (ad->amount > 0)
                html_raw(&h, "<div class=\"order\">Comprar <b>%.0f</b> acciones a %s = "
                             "<b>%s EUR</b></div>",
                         ad->qty, money_format(ad->price, m1, sizeof m1),
                         money_format(ad->amount, m2, sizeof m2));
            {
                char pr[ADV_MAX_REASONS][240], cn[ADV_MAX_REASONS][240];
                for (int j = 0; j < ad->n_pros; j++)
                    snprintf(pr[j], sizeof pr[0], "%s", ad->pros[j]);
                for (int j = 0; j < ad->n_cons; j++)
                    snprintf(cn[j], sizeof cn[0], "%s", ad->cons[j]);
                reasons(&h, pr, ad->n_pros, cn, ad->n_cons);
            }
            html_raw(&h, "<div style=\"margin-top:14px\">");
            if (!IS_NA(ad->value))
                bar_row(&h, "Valoracion", ad->value,
                        (snprintf(m1, sizeof m1, "%d", (int)(ad->value * 100)), m1),
                        ad->value >= 0.5 ? "var(--ok)" : "var(--warn)");
            if (!IS_NA(ad->quality))
                bar_row(&h, "Calidad del negocio", ad->quality,
                        (snprintf(m1, sizeof m1, "%d", (int)(ad->quality * 100)), m1),
                        ad->quality >= 0.5 ? "var(--ok)" : "var(--warn)");
            if (!IS_NA(ad->momentum))
                bar_row(&h, "Momento", ad->momentum,
                        (snprintf(m1, sizeof m1, "%d", (int)(ad->momentum * 100)), m1),
                        ad->momentum >= 0.5 ? "var(--ok)" : "var(--warn)");
            if (!IS_NA(ad->lowvol))
                bar_row(&h, "Tranquilidad", ad->lowvol,
                        (snprintf(m1, sizeof m1, "%d", (int)(ad->lowvol * 100)), m1),
                        ad->lowvol >= 0.5 ? "var(--ok)" : "var(--warn)");
            if (!IS_NA(ad->growth))
                bar_row(&h, "Crecimiento", ad->growth,
                        (snprintf(m1, sizeof m1, "%d", (int)(ad->growth * 100)), m1),
                        ad->growth >= 0.5 ? "var(--ok)" : "var(--warn)");
            html_raw(&h, "</div>");
            html_raw(&h, "<div class=\"how\">Percentiles dentro de SU sector, de 0 a 100. "
                         "Un EV/EBIT de 8x es caro en un banco y barato en software: "
                         "comparar contra el mercado entero no diria nada.</div>");
            html_raw(&h, "</div>\n");
        }

        /* Lo que el modelo NO recomienda comprar, con su motivo. */
        html_raw(&h, "<div class=\"sec\">Miradas y descartadas</div>\n");
        static const char *th[] = { "Ticker", "Empresa", "Que hacer", "Conviccion", "Motivo" };
        html_table_begin(&h, th, 5, "lllrl");
        for (size_t i = 0; i < ar->n; i++) {
            const Advice *ad = &ar->item[i];
            if (ad->kind == ADV_BUY || ad->kind == ADV_ADD) continue;
            html_row_begin(&h);
            html_cell(&h, "%s", ad->ticker);
            html_cell(&h, "%s", ad->name);
            html_cell_tag(&h, advice_kind_name(ad->kind), advice_tag(ad->kind));
            html_cell(&h, "%d", ad->conviction);
            html_cell(&h, "%s", ad->n_cons > 0 ? ad->cons[0] : ad->headline);
            html_row_end(&h);
        }
        html_table_end(&h);

        if (ar->n_notes > 0) {
            html_h2(&h, "En que se basa todo esto");
            for (int i = 0; i < ar->n_notes; i++)
                html_note(&h, "%s", ar->portfolio_notes[i]);
        }
    }

    html_warn(&h, "Son PROPUESTAS de un modelo, no ordenes ni asesoramiento. El sistema "
                  "no conoce tu horizonte, tu situacion fiscal completa ni lo que de "
                  "verdad aguantarias en una caida del 40%%.");
    report_disclaimer(&h);
    html_close(&h);
    return OK;
}
