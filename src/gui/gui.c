/* gui.c — la ventana de invest.
 *
 * QUÉ HACE ESTA VENTANA Y QUÉ NO
 *
 * Calcula y lanza el informe. No intenta presentar nada bonito, porque Win32
 * no sabe hacerlo sin dibujarlo todo a mano: sabe de botones y tablas, no de
 * tipografía ni jerarquía visual. Una aplicación de decisiones que se lee mal
 * es una aplicación que no se usa, así que la presentación se hace en HTML
 * (report_dashboard_html) y el navegador la abre solo al terminar.
 *
 * La lista de la izquierda es un resumen para echar un vistazo rápido; el
 * documento es la respuesta completa.
 *
 * Tres reglas de las que depende que esto funcione:
 *
 * 1. EL HILO DE LA VENTANA NUNCA CALCULA. Reconstruir el universo con 539
 *    instrumentos tarda; hacerlo aquí dejaría la ventana "no responde". Todo va
 *    a un hilo de trabajo que avisa con PostMessage.
 *
 * 2. LOS CONTROLES SON HIJOS DE LA VENTANA PRINCIPAL. WM_COMMAND va al PADRE
 *    del botón: en la primera versión colgaban del control de pestañas, los
 *    clics morían ahí y la aplicación entera parecía estropeada.
 *
 * 3. EL PANEL DE TEXTO NUNCA USA FONDO TRANSPARENTE. Un EDIT de sólo lectura
 *    manda WM_CTLCOLORSTATIC, y con SetBkMode(TRANSPARENT) pinta el texto nuevo
 *    SIN borrar el viejo: el panel se volvía ilegible a los dos clics. */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../analytics/stats.h"
#include "../core/log.h"
#include "../core/money.h"
#include "../model/advice.h"
#include "../model/holdings.h"
#include "../model/plan.h"
#include "../portfolio/book.h"
#include "../report/reports.h"

#define APP_TITLE  L"invest — qué comprar y qué vender"
#define DB_PATH    "data/invest.db"
#define OUT_DIR    "informes"
#define WM_JOB_DONE (WM_APP + 1)

enum { ID_LIST = 100, ID_STATUS, ID_DETAIL, ID_BTN_RUN, ID_BTN_HTML, ID_BTN_BUY,
       ID_EDIT_CASH, ID_LBL_CASH, ID_LBL_ECHO, ID_TITLE };

#define COL_BG     RGB(0xF4, 0xF4, 0xF1)
#define COL_CARD   RGB(0xFF, 0xFF, 0xFF)
#define COL_INK    RGB(0x1A, 0x1A, 0x18)
#define COL_DIM    RGB(0x6B, 0x6B, 0x66)
#define COL_GOOD   RGB(0x14, 0x5A, 0x36)
#define COL_BAD    RGB(0x99, 0x2A, 0x22)
#define COL_WARN   RGB(0x8A, 0x57, 0x12)
#define COL_ALT    RGB(0xFA, 0xFA, 0xF7)

/* Busca la raíz del proyecto desde el PROPIO EJECUTABLE, no desde el directorio
 * actual. Abrir build\invest-gui.exe con doble clic dejaba el cwd en build\, y
 * SQLite, en vez de fallar, CREABA una base vacía ahí: la aplicación arrancaba
 * tan contenta y decía "0 candidatos". Un error de ruta tiene que parecer un
 * error de ruta. */
static bool find_project_root(char *out, size_t cap)
{
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;

    char dir[MAX_PATH * 2];
    WideCharToMultiByte(CP_UTF8, 0, exe, -1, dir, sizeof dir, NULL, NULL);
    char *slash = strrchr(dir, '\\');
    if (slash) *slash = '\0';

    for (int up = 0; up < 4; up++) {
        char probe[MAX_PATH * 2 + 32];
        snprintf(probe, sizeof probe, "%s\\" DB_PATH, dir);
        for (char *p = probe; *p; p++) if (*p == '/') *p = '\\';
        if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) {
            snprintf(out, cap, "%s", dir);
            return true;
        }
        slash = strrchr(dir, '\\');
        if (!slash) break;
        *slash = '\0';
    }
    return false;
}

typedef struct {
    HWND   hwnd, list, detail, status, btn_run, btn_html, btn_buy, edit, lbl_cash,
           lbl_echo, title;
    HFONT  font, font_big, font_title, font_mono;
    HBRUSH br_bg, br_card;
    volatile LONG busy;
    HANDLE thread;
    char   last_html[512];
} Gui;

static Gui g;

/* ----------------------------------------------------------------- util --- */

static void set_status(const char *fmt, ...)
{
    char s[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    wchar_t w[600];
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, 600);
    SendMessageW(g.status, SB_SETTEXTW, 0, (LPARAM)w);
}

static void set_text(HWND h, const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return;
    wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof *w);
    if (!w) return;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    SetWindowTextW(h, w);
    free(w);
}

/* Le devuelve al usuario lo que el sistema ha ENTENDIDO de lo que escribió.
 * "1.000" son mil euros y "1,000.50" son mil con cincuenta, pero eso hay que
 * enseñarlo, no suponerlo: antes se interpretaba "1.000" como un euro y no
 * salía ninguna orden, sin ningún aviso. */
static void update_echo(void)
{
    wchar_t w[64] = L"";
    GetWindowTextW(g.edit, w, 64);
    char s[64];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, sizeof s, NULL, NULL);

    bool ok = false;
    Cents c = money_parse(s, &ok);
    char msg[160], fmt[48];
    if (!ok || c == 0)
        snprintf(msg, sizeof msg, "Sin dinero nuevo: solo se revisara lo que ya tienes.");
    else
        snprintf(msg, sizeof msg, "Entendido:  %s EUR", money_format(c, fmt, sizeof fmt));
    set_text(g.lbl_echo, msg);
}

static void list_clear(void)
{
    ListView_DeleteAllItems(g.list);
    HWND hdr = ListView_GetHeader(g.list);
    for (int i = Header_GetItemCount(hdr) - 1; i >= 0; i--)
        SendMessageW(g.list, LVM_DELETECOLUMN, (WPARAM)i, 0);
}

static void list_set(int row, int col, const char *s)
{
    wchar_t w[512];
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, 512);
    LVITEMW it;
    memset(&it, 0, sizeof it);
    it.iSubItem = col;
    it.pszText = w;
    SendMessageW(g.list, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
}

static void open_in_browser(const char *path)
{
    char full[1024];
    GetFullPathNameA(path, sizeof full, full, NULL);
    ShellExecuteA(g.hwnd, "open", full, NULL, NULL, SW_SHOWNORMAL);
}

/* ------------------------------------------------------------- trabajo --- */

#define MAXROWS 260
#define MAXCOLS 7

typedef struct { char cash[64]; } Job;

typedef struct {
    int  rows, cols;
    bool ok;
    char msg[400];
    char html[512];
    char summary[26000];
    char colname[MAXCOLS][40];
    int  colwidth[MAXCOLS];
    char cells[MAXROWS][MAXCOLS][80];
    char detail[MAXROWS][3000];
    int  color[MAXROWS];
    /* Para el boton "ya la he comprado": lo que el plan proponia en esa fila. */
    char rowticker[MAXROWS][24];
    double rowqty[MAXROWS];
    Cents rowprice[MAXROWS];
} JobResult;

static void rcol(JobResult *r, int i, const char *name, int w)
{
    snprintf(r->colname[i], sizeof r->colname[i], "%s", name);
    r->colwidth[i] = w;
}

static void rcell(JobResult *r, int row, int col, const char *fmt, ...)
{
    if (row >= MAXROWS || col >= MAXCOLS) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->cells[row][col], sizeof r->cells[row][col], fmt, ap);
    va_end(ap);
}

static void dcat(char *dst, size_t cap, const char *fmt, ...)
{
    size_t len = strlen(dst);
    if (len + 2 >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(dst + len, cap - len, fmt, ap);
    va_end(ap);
}

static int pctint(double v) { return IS_NA(v) ? -1 : (int)(v * 100.0 + 0.5); }

/* Un solo trabajo: revisa lo que tienes Y busca qué comprar. Eran dos pestañas
 * y era una división artificial — la pregunta del usuario es una sola. */
static JobResult *do_everything(Db *db, Arena *a, const Job *job)
{
    JobResult *r = (JobResult *)calloc(1, sizeof *r);
    if (!r) return NULL;
    r->cols = 6;
    rcol(r, 0, "Que hacer", 118);
    rcol(r, 1, "Ticker", 90);
    rcol(r, 2, "Que es", 300);
    rcol(r, 3, "Cuanto", 150);
    rcol(r, 4, "Peso", 90);
    rcol(r, 5, "En una frase", 700);

    bool cash_ok = false;
    Cents cash = money_parse(job->cash, &cash_ok);
    if (cash < 0) cash = 0;

    char m1[48], m2[48];
    int row = 0;
    char *sm = r->summary;
    size_t sc = sizeof r->summary;
    sm[0] = '\0';

    /* --- 1. Lo que ya tienes --- */
    HoldingsReview hr;
    bool have_hr = holdings_review(a, db, 0, cash, &hr) == OK;

    if (have_hr && hr.n > 0) {
        dcat(sm, sc, "LO QUE YA TIENES\r\n"
                     "========================================================\r\n\r\n");
        dcat(sm, sc, "%s\r\n\r\n", hr.headline);
        dcat(sm, sc, "Invertido  %14s EUR\r\n", money_format(hr.invested, m1, sizeof m1));
        dcat(sm, sc, "Efectivo   %14s EUR\r\n", money_format(hr.cash, m2, sizeof m2));
        if (!IS_NA(hr.total_unrealized_pct))
            dcat(sm, sc, "Resultado  %+14.1f%%\r\n", hr.total_unrealized_pct * 100.0);
        dcat(sm, sc, "\r\n");

        for (size_t i = 0; i < hr.n && row < MAXROWS; i++, row++) {
            const Holding *p = &hr.item[i];
            rcell(r, row, 0, "%s", hold_verdict_name(p->verdict));
            rcell(r, row, 1, "%s", p->ticker);
            rcell(r, row, 2, "%.40s", p->name);
            if (p->amount_action > 0)
                rcell(r, row, 3, "+%.0f = %s", p->qty_action,
                      money_format(p->amount_action, m1, sizeof m1));
            else
                rcell(r, row, 3, "%s EUR", money_format(p->market_value, m1, sizeof m1));
            rcell(r, row, 4, "%.1f%%", p->weight * 100.0);
            rcell(r, row, 5, "%.74s", p->headline);
            snprintf(r->rowticker[row], sizeof r->rowticker[0], "%s", p->ticker);
            r->rowqty[row] = p->qty_action > 0 ? p->qty_action : 1;
            r->rowprice[row] = p->price;

            switch (p->verdict) {
            case HOLD_ADD:   r->color[row] = 1; break;
            case HOLD_SELL:  r->color[row] = 2; break;
            case HOLD_TRIM: case HOLD_WATCH: r->color[row] = 3; break;
            default:         r->color[row] = 0;
            }

            char *d = r->detail[row];
            size_t cap = sizeof r->detail[row];
            d[0] = '\0';
            dcat(d, cap, "%s  -  %s\r\n"
                         "--------------------------------------------------------\r\n\r\n"
                         "QUE HACER:  %s\r\n\r\n%s\r\n\r\n",
                 p->ticker, p->name, hold_verdict_name(p->verdict), p->headline);
            if (p->amount_action > 0)
                dcat(d, cap, "Comprar %.0f mas a %s = %s EUR\r\n\r\n",
                     p->qty_action, money_format(p->price, m1, sizeof m1),
                     money_format(p->amount_action, m2, sizeof m2));
            if (p->n_pros) {
                dcat(d, cap, "A FAVOR\r\n");
                for (int j = 0; j < p->n_pros; j++) dcat(d, cap, "  +  %s\r\n\r\n", p->pros[j]);
            }
            if (p->n_cons) {
                dcat(d, cap, "EN CONTRA\r\n");
                for (int j = 0; j < p->n_cons; j++) dcat(d, cap, "  -  %s\r\n\r\n", p->cons[j]);
            }
            dcat(d, cap, "TU POSICION\r\n");
            dcat(d, cap, "  Titulos            %14.2f\r\n", p->qty);
            dcat(d, cap, "  Coste medio        %14s EUR\r\n", money_format(p->cost_avg, m1, sizeof m1));
            dcat(d, cap, "  Precio hoy         %14s EUR\r\n", money_format(p->price, m2, sizeof m2));
            dcat(d, cap, "  Valor              %14s EUR\r\n", money_format(p->market_value, m1, sizeof m1));
            dcat(d, cap, "  Ganancia latente   %14s EUR\r\n", money_format(p->unrealized, m2, sizeof m2));
            dcat(d, cap, "  Impuesto si vendes %14s EUR\r\n\r\n", money_format(p->tax_if_sold, m1, sizeof m1));
            dcat(d, cap, "COMO SE HA COMPORTADO\r\n");
            if (!IS_NA(p->ret_12m))   dcat(d, cap, "  12 meses           %+13.1f%%\r\n", p->ret_12m * 100.0);
            if (!IS_NA(p->volatility))dcat(d, cap, "  Volatilidad anual  %13.1f%%\r\n", p->volatility * 100.0);
            if (!IS_NA(p->max_dd))    dcat(d, cap, "  Peor caida (3a)    %13.1f%%\r\n", p->max_dd * 100.0);
            if (!IS_NA(p->from_52w_high))
                dcat(d, cap, "  Frente a su maximo %+13.1f%%\r\n", p->from_52w_high * 100.0);
            if (!IS_NA(p->expense_ratio))
                dcat(d, cap, "  Coste del fondo    %13.2f%% anual\r\n", p->expense_ratio * 100.0);
            dcat(d, cap, "\r\nCON QUE SE HA JUZGADO\r\n%s\r\n", p->judged_on);
        }

        if (hr.n_notes > 0) {
            dcat(sm, sc, "LO PRIMERO\r\n"
                         "========================================================\r\n\r\n");
            for (int i = 0; i < hr.n_notes; i++) dcat(sm, sc, "%s\r\n\r\n", hr.notes[i]);
        }
    } else {
        dcat(sm, sc, "NO TIENES NADA REGISTRADO\r\n"
                     "========================================================\r\n\r\n"
                     "Asi que lo de abajo son ideas de entrada, no ajustes.\r\n\r\n");
    }

    /* --- 2. Qué comprar --- */
    AdviceReport ar;
    bool have_ar = advice_build(a, db, 0, cash, 12, -1, &ar) == OK;

    if (have_ar) {
        dcat(sm, sc, "QUE COMPRAR%s\r\n"
                     "========================================================\r\n\r\n",
             cash > 0 ? "" : "  (sin dinero nuevo: solo son ideas)");

        if (ar.has_core) {
            for (size_t i = 0; i < ar.core.n && row < MAXROWS; i++) {
                const CoreFund *f = &ar.core.fund[i];
                if (!f->recommended) continue;
                rcell(r, row, 0, "EL NUCLEO");
                rcell(r, row, 1, "%s", f->ticker);
                rcell(r, row, 2, "%.40s", f->name);
                if (f->amount > 0) {
                    rcell(r, row, 3, "%.0f = %s", f->qty,
                          money_format(f->amount, m1, sizeof m1));
                    dcat(sm, sc, "COMPRAR  %-8s  %4.0f x %10s = %10s EUR\r\n         %s\r\n\r\n",
                         f->ticker, f->qty, money_format(f->price, m1, sizeof m1),
                         money_format(f->amount, m2, sizeof m2), f->name);
                } else {
                    rcell(r, row, 3, "-");
                }
                rcell(r, row, 4, "%.0f%%", f->weight_target * 100.0);
                rcell(r, row, 5, "%.74s", f->headline);
                snprintf(r->rowticker[row], sizeof r->rowticker[0], "%s", f->ticker);
                r->rowqty[row] = f->qty > 0 ? f->qty : 1;
                r->rowprice[row] = f->price;
                r->color[row] = 1;

                char *d = r->detail[row];
                size_t cap = sizeof r->detail[row];
                d[0] = '\0';
                dcat(d, cap, "%s  -  %s\r\nEL NUCLEO DE LA CARTERA\r\n"
                             "--------------------------------------------------------\r\n\r\n%s\r\n\r\n",
                     f->ticker, f->name, f->headline);
                if (f->amount > 0)
                    dcat(d, cap, "Comprar %.0f participaciones a %s = %s EUR\r\n\r\n",
                         f->qty, money_format(f->price, m1, sizeof m1),
                         money_format(f->amount, m2, sizeof m2));
                for (int j = 0; j < f->n_pros; j++) dcat(d, cap, "  +  %s\r\n\r\n", f->pros[j]);
                for (int j = 0; j < f->n_cons; j++) dcat(d, cap, "  -  %s\r\n\r\n", f->cons[j]);
                dcat(d, cap, "POR QUE ESTE Y NO OTRO\r\n%s\r\n", ar.core.rationale);
                row++;
            }
        }

        for (size_t i = 0; i < ar.n && row < MAXROWS; i++) {
            const Advice *ad = &ar.item[i];
            if (ad->kind != ADV_BUY && ad->kind != ADV_ADD) continue;
            rcell(r, row, 0, "%s", advice_kind_name(ad->kind));
            rcell(r, row, 1, "%s", ad->ticker);
            rcell(r, row, 2, "%.40s", ad->name);
            if (ad->amount > 0) {
                rcell(r, row, 3, "%.0f = %s", ad->qty,
                      money_format(ad->amount, m1, sizeof m1));
                dcat(sm, sc, "COMPRAR  %-8s  %4.0f x %10s = %10s EUR\r\n         %.44s\r\n\r\n",
                     ad->ticker, ad->qty, money_format(ad->price, m1, sizeof m1),
                     money_format(ad->amount, m2, sizeof m2), ad->name);
            } else {
                rcell(r, row, 3, "-");
            }
            rcell(r, row, 4, "%.1f%%", ad->weight_target * 100.0);
            rcell(r, row, 5, "%.74s", ad->headline);
            snprintf(r->rowticker[row], sizeof r->rowticker[0], "%s", ad->ticker);
            r->rowqty[row] = ad->qty > 0 ? ad->qty : 1;
            r->rowprice[row] = ad->price;
            r->color[row] = 1;

            char *d = r->detail[row];
            size_t cap = sizeof r->detail[row];
            d[0] = '\0';
            dcat(d, cap, "%s  -  %s\r\n%s | conviccion %d/100\r\n"
                         "--------------------------------------------------------\r\n\r\n%s\r\n\r\n",
                 ad->ticker, ad->name, ad->sector[0] ? ad->sector : "sin sector",
                 ad->conviction, ad->headline);
            if (ad->amount > 0)
                dcat(d, cap, "Comprar %.0f acciones a %s = %s EUR\r\n\r\n",
                     ad->qty, money_format(ad->price, m1, sizeof m1),
                     money_format(ad->amount, m2, sizeof m2));
            if (ad->n_pros) {
                dcat(d, cap, "A FAVOR\r\n");
                for (int j = 0; j < ad->n_pros; j++) dcat(d, cap, "  +  %s\r\n\r\n", ad->pros[j]);
            }
            if (ad->n_cons) {
                dcat(d, cap, "EN CONTRA\r\n");
                for (int j = 0; j < ad->n_cons; j++) dcat(d, cap, "  -  %s\r\n\r\n", ad->cons[j]);
            }
            dcat(d, cap, "PERCENTILES DENTRO DE SU SECTOR (0-100)\r\n");
            dcat(d, cap, "  Valoracion %4d   Calidad %4d   Momento %4d\r\n",
                 pctint(ad->value), pctint(ad->quality), pctint(ad->momentum));
            dcat(d, cap, "  Tranquila  %4d   Crecim. %4d\r\n", pctint(ad->lowvol), pctint(ad->growth));
            row++;
        }

        /* Las ventas propuestas del plan, que no salen de holdings. */
        for (size_t i = 0; i < ar.n && row < MAXROWS; i++) {
            const Advice *ad = &ar.item[i];
            if (ad->kind != ADV_SELL && ad->kind != ADV_TRIM) continue;
            if (ad->amount <= 0) continue;
            dcat(sm, sc, "%-8s %-8s  %4.0f x %10s = %10s EUR\r\n",
                 ad->kind == ADV_SELL ? "VENDER" : "RECORTAR", ad->ticker, ad->qty,
                 money_format(ad->price, m1, sizeof m1),
                 money_format(ad->amount, m2, sizeof m2));
            if (ad->tax_if_sold > 0)
                dcat(sm, sc, "         Hacienda se lleva %s EUR\r\n",
                     money_format(ad->tax_if_sold, m1, sizeof m1));
            dcat(sm, sc, "\r\n");
        }

        dcat(sm, sc, "\r\nEN QUE SE BASA\r\n"
                     "========================================================\r\n\r\n");
        for (int i = 0; i < ar.n_notes; i++) dcat(sm, sc, "%s\r\n\r\n", ar.portfolio_notes[i]);
    }

    /* EL PLAN DE COMPRA. Se calcula al final pero se pinta arriba del todo:
     * es la respuesta a la pregunta que se ha venido a hacer. */
    PurchasePlan pp;
    bool have_pp = have_ar && plan_build(a, db, &ar, have_hr ? &hr : NULL, cash, &pp) == OK;

    if (have_pp && pp.n_orders > 0) {
        /* Insertar al principio: se desplazan las filas ya escritas. */
        int k = pp.n_orders;
        if (row + k > MAXROWS) k = MAXROWS - row;
        for (int i = row - 1; i >= 0; i--) {
            if (i + k >= MAXROWS) continue;
            memcpy(r->cells[i + k], r->cells[i], sizeof r->cells[0]);
            memcpy(r->detail[i + k], r->detail[i], sizeof r->detail[0]);
            memcpy(r->rowticker[i + k], r->rowticker[i], sizeof r->rowticker[0]);
            r->rowqty[i + k] = r->rowqty[i];
            r->rowprice[i + k] = r->rowprice[i];
            r->color[i + k] = r->color[i];
        }
        for (int i = 0; i < k; i++) {
            const PlanOrder *o = &pp.order[i];
            rcell(r, i, 0, "COMPRA %d", o->order);
            rcell(r, i, 1, "%s", o->ticker);
            rcell(r, i, 2, "%.40s", o->name);
            rcell(r, i, 3, "%s EUR", money_format(o->amount, m1, sizeof m1));
            rcell(r, i, 4, "%.0f x %s", o->qty, money_format(o->price, m2, sizeof m2));
            rcell(r, i, 5, "%s, en %s", o->market, o->currency);
            snprintf(r->rowticker[i], sizeof r->rowticker[0], "%s", o->ticker);
            r->rowqty[i] = o->qty;
            r->rowprice[i] = o->price;
            r->color[i] = 1;

            char *d = r->detail[i];
            size_t cap = sizeof r->detail[i];
            d[0] = 0;
            dcat(d, cap, "ORDEN %d DE %d\r\n\r\nCOMPRA %s EUR DE %s\r\n%s\r\n"
                         "--------------------------------------------------------\r\n\r\n",
                 o->order, pp.n_orders, money_format(o->amount, m1, sizeof m1),
                 o->ticker, o->name);
            dcat(d, cap, "Titulos              %12.0f\r\n", o->qty);
            dcat(d, cap, "Precio por titulo    %12s EUR\r\n", money_format(o->price, m1, sizeof m1));
            dcat(d, cap, "Importe              %12s EUR\r\n", money_format(o->amount, m2, sizeof m2));
            dcat(d, cap, "Comision estimada    %12s EUR  (%.2f%%)\r\n",
                 money_format(o->commission, m1, sizeof m1), o->commission_pct * 100.0);
            dcat(d, cap, "SALE DE TU CUENTA    %12s EUR\r\n\r\n", money_format(o->total, m2, sizeof m2));
            dcat(d, cap, "DONDE\r\n  %s, en %s\r\n\r\n", o->market, o->currency);
            dcat(d, cap, "POR QUE\r\n  %s\r\n\r\n", o->why);
            dcat(d, cap, "%s\r\n", pp.when);
        }
        row += k;

        /* El resumen empieza por el plan, no por la teoria. */
        char head[13000];
        head[0] = 0;
        dcat(head, sizeof head, "TU PLAN DE COMPRA\r\n"
                                "========================================================\r\n\r\n");
        dcat(head, sizeof head, "%s\r\n\r\n", pp.headline);
        for (int i = 0; i < pp.n_orders; i++) {
            const PlanOrder *o = &pp.order[i];
            dcat(head, sizeof head, "%d) COMPRA %s EUR de %s\r\n", o->order,
                 money_format(o->amount, m1, sizeof m1), o->ticker);
            dcat(head, sizeof head, "   %.46s\r\n", o->name);
            dcat(head, sizeof head, "   %.0f titulos x %s + %s comision = %s EUR\r\n",
                 o->qty, money_format(o->price, m1, sizeof m1),
                 money_format(o->commission, m2, sizeof m2),
                 money_format(o->total, m1, sizeof m1));
            dcat(head, sizeof head, "   %s\r\n\r\n", o->market);
        }
        dcat(head, sizeof head, "TOTAL  %s EUR   comisiones %s   sobra %s\r\n\r\n",
             money_format(pp.spent, m1, sizeof m1),
             money_format(pp.commission_total, m2, sizeof m2),
             money_format(pp.leftover, m1, sizeof m1));
        dcat(head, sizeof head, "%s\r\n\r\n", pp.when);
        for (int i = 0; i < pp.n_notes; i++) dcat(head, sizeof head, "%s\r\n\r\n", pp.notes[i]);
        if (pp.n_later > 0) {
            dcat(head, sizeof head, "PARA LA SIGUIENTE APORTACION\r\n");
            for (int i = 0; i < pp.n_later; i++)
                dcat(head, sizeof head, "   %-9s %.40s\r\n", pp.later[i].ticker, pp.later[i].name);
            dcat(head, sizeof head, "\r\n");
        }
        dcat(head, sizeof head, "\r\n");
        /* El resumen anterior (cartera + ideas) va detras del plan. */
        size_t used = strlen(head);
        size_t room = sizeof r->summary - used - 1;
        memmove(r->summary + used, r->summary, room < strlen(r->summary) ? room : strlen(r->summary) + 1);
        memcpy(r->summary, head, used);
        r->summary[sizeof r->summary - 1] = 0;
    }

    r->rows = row;
    r->ok = have_hr || have_ar;

    if (!r->ok) {
        snprintf(r->msg, sizeof r->msg, "%s", err_msg());
        dcat(sm, sc, "No se ha podido calcular.\r\n\r\n%s\r\n", err_msg());
        return r;
    }

    CreateDirectoryA(OUT_DIR, NULL);
    snprintf(r->html, sizeof r->html, OUT_DIR "/que-hacer.html");
    if (report_dashboard_html(a, have_hr ? &hr : NULL, have_ar ? &ar : NULL,
                              have_pp ? &pp : NULL, cash, r->html) != OK)
        r->html[0] = '\0';

    snprintf(r->msg, sizeof r->msg,
             "%zu posiciones revisadas | %zu ideas de compra | dinero nuevo %s EUR",
             have_hr ? hr.n : 0, have_ar ? (ar.n_buy + ar.n_add) : 0,
             money_format(cash, m1, sizeof m1));
    return r;
}

static DWORD WINAPI worker(LPVOID param)
{
    Job *job = (Job *)param;
    JobResult *r = NULL;
    Db db;
    Arena a;

    if (db_open(&db, DB_PATH) != OK || db_migrate(&db) != OK) {
        r = (JobResult *)calloc(1, sizeof *r);
        if (r) snprintf(r->summary, sizeof r->summary,
                        "No se ha podido abrir la base de datos %s.", DB_PATH);
    } else if (arena_init(&a, 1024u << 20, "gui") != OK) {
        r = (JobResult *)calloc(1, sizeof *r);
        if (r) snprintf(r->summary, sizeof r->summary, "Sin memoria suficiente.");
        db_close(&db);
    } else {
        r = do_everything(&db, &a, job);
        arena_free(&a);
        db_close(&db);
    }
    free(job);
    PostMessageW(g.hwnd, WM_JOB_DONE, 0, (LPARAM)r);
    return 0;
}

static void start_job(void)
{
    if (InterlockedCompareExchange(&g.busy, 1, 0) != 0) {
        set_status("Ya hay un calculo en marcha; espera a que termine.");
        return;
    }
    Job *job = (Job *)calloc(1, sizeof *job);
    if (!job) { InterlockedExchange(&g.busy, 0); return; }

    wchar_t w[64] = L"";
    GetWindowTextW(g.edit, w, 64);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, job->cash, sizeof job->cash, NULL, NULL);

    EnableWindow(g.btn_run, FALSE);
    EnableWindow(g.btn_html, FALSE);
    list_clear();
    set_status("Calculando sobre 539 instrumentos y 495 juegos de cuentas...");
    set_text(g.detail, "Trabajando...\r\n\r\nSe revisa tu cartera, se reconstruye el "
                       "universo entero y se cruzan los datos.\r\nTarda unos segundos; la "
                       "ventana sigue respondiendo.");

    if (g.thread) { CloseHandle(g.thread); g.thread = NULL; }
    g.thread = CreateThread(NULL, 0, worker, job, 0, NULL);
    if (!g.thread) {
        free(job);
        InterlockedExchange(&g.busy, 0);
        EnableWindow(g.btn_run, TRUE);
        set_status("No se ha podido crear el hilo de calculo.");
    }
}

/* ---------------------------------------------------------------- vista --- */

static JobResult *g_last;

static void layout(void)
{
    RECT rc;
    GetClientRect(g.hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    const int M = 16, ST = 26;

    MoveWindow(g.title,    M, M, W - 2 * M, 30, TRUE);

    int y = M + 36;
    MoveWindow(g.lbl_cash, M + 2, y + 9, 250, 22, TRUE);
    MoveWindow(g.edit,     M + 256, y + 5, 140, 28, TRUE);
    MoveWindow(g.btn_run,  M + 410, y, 230, 38, TRUE);
    MoveWindow(g.btn_html, M + 650, y, 210, 38, TRUE);
    MoveWindow(g.btn_buy,  M + 870, y, 190, 38, TRUE);
    MoveWindow(g.lbl_echo, M + 256, y + 40, 420, 20, TRUE);

    y += 68;
    int detail_w = W / 3;
    if (detail_w < 400) detail_w = 400;
    if (detail_w > 580) detail_w = 580;
    int h = H - y - ST - M;
    if (h < 80) h = 80;
    int list_w = W - 2 * M - detail_w - 14;
    if (list_w < 220) list_w = 220;

    MoveWindow(g.list,   M, y, list_w, h, TRUE);
    MoveWindow(g.detail, M + list_w + 14, y, detail_w, h, TRUE);
    MoveWindow(g.status, 0, H - ST, W, ST, TRUE);
}

static void on_done(JobResult *r)
{
    InterlockedExchange(&g.busy, 0);
    EnableWindow(g.btn_run, TRUE);
    if (!r) { set_status("El calculo no ha devuelto nada."); return; }

    free(g_last);
    g_last = r;

    list_clear();
    for (int i = 0; i < r->cols; i++) {
        wchar_t w[64];
        MultiByteToWideChar(CP_UTF8, 0, r->colname[i], -1, w, 64);
        LVCOLUMNW c;
        memset(&c, 0, sizeof c);
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = w;
        c.cx = r->colwidth[i];
        SendMessageW(g.list, LVM_INSERTCOLUMNW, (WPARAM)i, (LPARAM)&c);
    }
    static wchar_t empty[2] = L"";
    for (int i = 0; i < r->rows; i++) {
        LVITEMW it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = empty;
        SendMessageW(g.list, LVM_INSERTITEMW, 0, (LPARAM)&it);
        for (int c = 0; c < r->cols; c++) list_set(i, c, r->cells[i][c]);
    }

    set_text(g.detail, r->summary[0] ? r->summary : "Sin resultados.");
    set_status("%s", r->msg[0] ? r->msg : "Listo.");

    /* El informe se abre solo: es la respuesta completa y bien presentada, y
     * obligar a pulsar otro boton para verla solo anade un paso. */
    if (r->html[0]) {
        snprintf(g.last_html, sizeof g.last_html, "%s", r->html);
        EnableWindow(g.btn_html, TRUE);
        open_in_browser(r->html);
    }
}

/* ------------------------------------------------- registrar una compra --- */

/* "Ya la he comprado": apunta la operación sin salir de la aplicación.
 *
 * Cierra el bucle que Rubén describió: el sistema dice qué comprar, tú lo
 * compras en el broker, se lo dices, y a partir de ahí las recomendaciones
 * tienen en cuenta esa posición. Antes ese paso del medio obligaba a irse a la
 * línea de comandos, que es exactamente donde se abandona una herramienta.
 *
 * Los campos vienen RELLENOS con lo que el plan proponía, porque lo normal es
 * que hayas comprado eso: corregir un número es más fácil que escribir cuatro. */

typedef struct {
    char ticker[24];
    char qty[32];
    char price[32];
    char date[16];
    bool accepted;
} BuyForm;

static BuyForm g_form;

enum { ID_F_TICKER = 400, ID_F_QTY, ID_F_PRICE, ID_F_DATE, ID_F_OK, ID_F_CANCEL };

static HWND g_f_qty, g_f_price, g_f_date;

static void form_get(HWND h, char *out, size_t n)
{
    wchar_t w[64] = L"";
    GetWindowTextW(h, w, 64);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL);
}

static LRESULT CALLBACK buyproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == ID_F_OK) {
            form_get(g_f_qty, g_form.qty, sizeof g_form.qty);
            form_get(g_f_price, g_form.price, sizeof g_form.price);
            form_get(g_f_date, g_form.date, sizeof g_form.date);
            g_form.accepted = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (LOWORD(wp) == ID_F_CANCEL) { DestroyWindow(hwnd); return 0; }
        return 0;

    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        SetTextColor((HDC)wp, COL_INK);
        return (LRESULT)g.br_bg;

    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wp, &rc, g.br_bg);
        return 1;
    }

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND mkf(HWND parent, const wchar_t *cls, const wchar_t *text, DWORD style,
                int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(0, cls, text, style | WS_CHILD | WS_VISIBLE,
                             x, y, w, h, parent, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g.font, TRUE);
    return c;
}

/* Devuelve true si el usuario confirmó. Bloquea la ventana principal mientras
 * tanto, como cualquier diálogo modal. */
static bool ask_purchase(const char *ticker, double qty, Cents price)
{
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = buyproc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.hbrBackground = g.br_bg;
        wc.lpszClassName = L"InvestBuyDlg";
        RegisterClassExW(&wc);
        registered = true;
    }

    memset(&g_form, 0, sizeof g_form);
    snprintf(g_form.ticker, sizeof g_form.ticker, "%s", ticker);

    RECT pr;
    GetWindowRect(g.hwnd, &pr);
    int W = 430, H = 290;
    int x = pr.left + ((pr.right - pr.left) - W) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - H) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"InvestBuyDlg",
                               L"Registrar una compra",
                               WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                               x, y, W, H, g.hwnd, NULL, GetModuleHandleW(NULL), NULL);
    if (!dlg) return false;

    wchar_t wt[64];
    MultiByteToWideChar(CP_UTF8, 0, ticker, -1, wt, 64);

    mkf(dlg, L"STATIC", L"Vas a apuntar una compra de:", SS_LEFT, 20, 16, 380, 20, 0);
    HWND lt = mkf(dlg, L"STATIC", wt, SS_LEFT, 20, 38, 380, 26, ID_F_TICKER);
    SendMessageW(lt, WM_SETFONT, (WPARAM)g.font_title, TRUE);

    char buf[48];
    wchar_t wb[64];

    mkf(dlg, L"STATIC", L"Titulos:", SS_LEFT, 20, 82, 120, 20, 0);
    snprintf(buf, sizeof buf, "%.0f", qty > 0 ? qty : 1.0);
    MultiByteToWideChar(CP_UTF8, 0, buf, -1, wb, 64);
    g_f_qty = mkf(dlg, L"EDIT", wb, WS_BORDER | WS_TABSTOP, 150, 79, 120, 26, ID_F_QTY);

    mkf(dlg, L"STATIC", L"Precio por titulo:", SS_LEFT, 20, 116, 130, 20, 0);
    money_format(price, buf, sizeof buf);
    MultiByteToWideChar(CP_UTF8, 0, buf, -1, wb, 64);
    g_f_price = mkf(dlg, L"EDIT", wb, WS_BORDER | WS_TABSTOP, 150, 113, 120, 26, ID_F_PRICE);

    mkf(dlg, L"STATIC", L"Fecha:", SS_LEFT, 20, 150, 120, 20, 0);
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        swprintf(wb, 64, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    }
    g_f_date = mkf(dlg, L"EDIT", wb, WS_BORDER | WS_TABSTOP, 150, 147, 120, 26, ID_F_DATE);

    mkf(dlg, L"STATIC",
        L"Corrige lo que no coincida con lo que te ha ejecutado el broker.",
        SS_LEFT, 20, 182, 390, 34, 0);

    mkf(dlg, L"BUTTON", L"Apuntar la compra", BS_DEFPUSHBUTTON | WS_TABSTOP,
        20, 220, 190, 34, ID_F_OK);
    mkf(dlg, L"BUTTON", L"Cancelar", BS_PUSHBUTTON | WS_TABSTOP,
        222, 220, 120, 34, ID_F_CANCEL);

    EnableWindow(g.hwnd, FALSE);
    SetFocus(g_f_qty);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(dlg, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    EnableWindow(g.hwnd, TRUE);
    SetForegroundWindow(g.hwnd);
    return g_form.accepted;
}

/* Apunta la compra en la base. Devuelve un mensaje para la barra de estado. */
static void record_purchase(const char *ticker, double qty_hint, Cents price_hint)
{
    if (!ask_purchase(ticker, qty_hint, price_hint)) {
        set_status("Compra no apuntada.");
        return;
    }

    bool ok = false;
    double qty = atof(g_form.qty);
    Cents price = money_parse(g_form.price, &ok);
    Date d = 0;

    if (qty <= 0) { set_status("Numero de titulos invalido."); return; }
    if (!ok || price <= 0) { set_status("Precio invalido."); return; }
    if (date_parse(g_form.date, &d) != OK) {
        set_status("Fecha invalida: usa el formato 2026-09-19.");
        return;
    }

    Db db;
    if (db_open(&db, DB_PATH) != OK || db_migrate(&db) != OK) {
        set_status("No se ha podido abrir la base de datos.");
        return;
    }

    Tx t;
    memset(&t, 0, sizeof t);
    t.kind = TX_BUY;
    t.d = d;
    t.qty = qty;
    t.price = price;
    t.fx = 1.0;
    snprintf(t.currency, sizeof t.currency, "EUR");
    snprintf(t.ticker, sizeof t.ticker, "%s", ticker);

    Err e = book_tx_add(&db, &t);
    db_close(&db);

    char m1[48];
    if (e == OK) {
        set_status("Apuntado: %.0f de %s a %s EUR. Vuelve a calcular para verlo.",
                   qty, ticker, money_format(price, m1, sizeof m1));
        /* Recalcular solo: si no, la pantalla sigue mostrando el plan viejo y
         * parece que no ha pasado nada. */
        start_job();
    } else {
        set_status("No se ha podido apuntar la compra.");
    }
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        layout();
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = 1000;
        mm->ptMinTrackSize.y = 620;
        return 0;
    }

    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wp, &rc, g.br_bg);
        return 1;
    }

    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        /* El EDIT de solo lectura llega aqui, no a CTLCOLOREDIT. Con fondo
         * TRANSPARENT pintaria el texto nuevo encima del viejo sin borrarlo. */
        if ((HWND)lp == g.detail) {
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, COL_CARD);
            SetTextColor(dc, COL_INK);
            return (LRESULT)g.br_card;
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, ((HWND)lp == g.lbl_cash || (HWND)lp == g.lbl_echo)
                         ? COL_DIM : COL_INK);
        return (LRESULT)g.br_bg;
    }

    case WM_COMMAND:
        if (LOWORD(wp) == ID_BTN_RUN)  start_job();
        if (LOWORD(wp) == ID_BTN_HTML && g.last_html[0]) open_in_browser(g.last_html);
        if (LOWORD(wp) == ID_BTN_BUY && g_last) {
            int sel = (int)SendMessageW(g.list, LVM_GETNEXTITEM, (WPARAM)-1,
                                        (LPARAM)LVNI_SELECTED);
            if (sel >= 0 && sel < g_last->rows && g_last->rowticker[sel][0])
                record_purchase(g_last->rowticker[sel], g_last->rowqty[sel],
                                g_last->rowprice[sel]);
            else
                set_status("Selecciona primero la fila de lo que has comprado.");
        }
        /* Al teclear en el campo de dinero, decir en el acto lo que se entiende. */
        if (LOWORD(wp) == ID_EDIT_CASH && HIWORD(wp) == EN_CHANGE) update_echo();
        return 0;

    case WM_NOTIFY: {
        NMHDR *nm = (NMHDR *)lp;
        if (nm->idFrom == ID_LIST && nm->code == LVN_ITEMCHANGED) {
            NMLISTVIEW *lv = (NMLISTVIEW *)lp;
            if ((lv->uNewState & LVIS_SELECTED) && g_last &&
                lv->iItem >= 0 && lv->iItem < g_last->rows) {
                set_text(g.detail, g_last->detail[lv->iItem][0]
                                   ? g_last->detail[lv->iItem] : g_last->summary);
                EnableWindow(g.btn_buy, g_last->rowticker[lv->iItem][0] != 0);
            }
            return 0;
        }
        if (nm->idFrom == ID_LIST && nm->code == NM_CUSTOMDRAW) {
            NMLVCUSTOMDRAW *cd = (NMLVCUSTOMDRAW *)lp;
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                int i = (int)cd->nmcd.dwItemSpec;
                cd->clrText = COL_INK;
                if (g_last && i >= 0 && i < g_last->rows) {
                    switch (g_last->color[i]) {
                    case 1: cd->clrText = COL_GOOD; break;
                    case 2: cd->clrText = COL_BAD;  break;
                    case 3: cd->clrText = COL_WARN; break;
                    default: break;
                    }
                }
                if (i % 2) cd->clrTextBk = COL_ALT;
                return CDRF_NEWFONT;
            }
            return CDRF_DODEFAULT;
        }
        return 0;
    }

    case WM_JOB_DONE:
        on_done((JobResult *)lp);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* El padre es SIEMPRE g.hwnd: WM_COMMAND va al padre del control. */
static HWND mk(const wchar_t *cls, const wchar_t *text, DWORD style, int id, HFONT f)
{
    HWND h = CreateWindowExW(0, cls, text, style | WS_CHILD | WS_VISIBLE,
                             0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(NULL), NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM)(f ? f : g.font), TRUE);
    return h;
}

static const char *k_welcome =
    "ESCRIBE CUANTO DINERO TIENES Y PULSA EL BOTON\r\n"
    "========================================================\r\n\r\n"
    "Te dira dos cosas:\r\n\r\n"
    "  1. QUE HACER CON LO QUE YA TIENES\r\n"
    "     Cada posicion, con veredicto: ampliar, mantener,\r\n"
    "     recortar o vender. Con sus numeros y con lo que te\r\n"
    "     costaria en impuestos deshacerla.\r\n\r\n"
    "  2. QUE COMPRAR ADEMAS\r\n"
    "     Con nombre, cantidad de acciones y euros.\r\n\r\n"
    "Lo decide cruzando 539 instrumentos y 495 juegos de\r\n"
    "cuentas trimestrales: valoracion, calidad del negocio,\r\n"
    "momento, riesgo, crecimiento, tu cartera y tus lotes\r\n"
    "fiscales.\r\n\r\n"
    "Al terminar se abre solo el informe completo en el\r\n"
    "navegador. Esta ventana es el resumen rapido.\r\n\r\n"
    "NO ES ASESORAMIENTO FINANCIERO.";

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    (void)prev; (void)cmdline;

    INITCOMMONCONTROLSEX icc = { sizeof icc,
        ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    char root[MAX_PATH * 2];
    if (!find_project_root(root, sizeof root)) {
        MessageBoxW(NULL,
            L"No encuentro data\\invest.db partiendo de la carpeta del programa.\n\n"
            L"El ejecutable tiene que estar dentro del proyecto y la base de datos "
            L"tiene que existir ya.",
            L"invest — falta la base de datos", MB_ICONERROR | MB_OK);
        return 1;
    }
    SetCurrentDirectoryA(root);

    log_set_level(LOG_WARN);
    log_open_file("data/invest.log");

    g.br_bg = CreateSolidBrush(COL_BG);
    g.br_card = CreateSolidBrush(COL_CARD);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = g.br_bg;
    wc.lpszClassName = L"InvestMainWnd";
    wc.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    RegisterClassExW(&wc);

    g.font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g.font_big = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g.font_title = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g.font_mono = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              FIXED_PITCH | FF_MODERN, L"Consolas");

    g.hwnd = CreateWindowExW(0, L"InvestMainWnd", APP_TITLE, WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 1480, 880,
                             NULL, NULL, inst, NULL);
    if (!g.hwnd) return 1;

    g.title    = mk(L"STATIC", L"¿Qué compro y qué vendo?",
                    SS_LEFT, ID_TITLE, g.font_title);
    g.lbl_cash = mk(L"STATIC", L"Dinero que tengo para invertir:", SS_LEFT,
                    ID_LBL_CASH, g.font_big);
    g.edit     = mk(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
                    ID_EDIT_CASH, g.font_big);
    g.btn_run  = mk(L"BUTTON", L"Dime qué hacer", BS_DEFPUSHBUTTON | WS_TABSTOP,
                    ID_BTN_RUN, g.font_big);
    g.btn_html = mk(L"BUTTON", L"Abrir informe completo", BS_PUSHBUTTON | WS_TABSTOP,
                    ID_BTN_HTML, g.font);
    g.lbl_echo = mk(L"STATIC", L"", SS_LEFT, ID_LBL_ECHO, g.font);
    EnableWindow(g.btn_html, FALSE);

    g.list = mk(WC_LISTVIEWW, L"",
                LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP,
                ID_LIST, g.font);
    ListView_SetExtendedListViewStyle(g.list,
        LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);

    g.detail = mk(L"EDIT", L"", WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                  ID_DETAIL, g.font_mono);

    g.status = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
                               WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                               0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)ID_STATUS, inst, NULL);
    SendMessageW(g.status, WM_SETFONT, (WPARAM)g.font, TRUE);

    layout();
    update_echo();
    set_text(g.detail, k_welcome);
    set_status("Listo. Escribe cuanto dinero tienes y pulsa el boton.");

    ShowWindow(g.hwnd, show);
    UpdateWindow(g.hwnd);
    SetFocus(g.edit);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(g.hwnd, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    free(g_last);
    log_close();
    return 0;
}
