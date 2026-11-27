/* invest — sistema de apoyo a la inversión en acciones a largo plazo.
 * Fase 1 en curso: cimientos + precios EOD + fundamentales point-in-time (EDGAR).
 *
 * Esto NO es asesoramiento financiero. Ver research/00-INDICE.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif

#include "core/date.h"
#include "core/err.h"
#include "core/log.h"
#include "core/mem.h"
#include "core/money.h"
#include "data/db.h"
#include "data/http.h"
#include "data/concepts.h"
#include "data/src_edgar.h"
#include "data/src_stooq.h"
#include "data/src_tiingo.h"
#include "data/src_yahoo.h"
#include "data/validate.h"
#include "model/factor.h"
#include "model/universe.h"
#include "model/holdings.h"
#include "model/plan.h"
#include "report/ficha.h"
#include "portfolio/book.h"
#include "report/portfolio.h"
#include "model/optimize.h"
#include "model/rules.h"
#include "portfolio/tax_es.h"
#include "analytics/stats.h"
#include "backtest/engine.h"
#include "report/backtest.h"
#include "report/rebalance.h"
#include "report/reports.h"
#include "report/screen.h"

#define INVEST_VERSION "0.8.0-gui"

#ifndef INVEST_BUILD_REV
#define INVEST_BUILD_REV "dev"
#endif

typedef struct {
    const char *db_path;
    const char *cache_dir;
    const char *log_path;
    const char *user_agent;
    const char *source;           /* tiingo | stooq */
    const char *token;
    int   cache_ttl;
    bool  verbose;
    bool  no_cache;
} Options;

static void options_default(Options *o)
{
    memset(o, 0, sizeof *o);
    o->db_path    = "data/invest.db";
    o->cache_dir  = "data/cache";
    o->log_path   = "data/invest.log";
    o->cache_ttl  = 0;            /* histórico EOD: no caduca solo */
    o->source     = "yahoo";
    o->token      = getenv("TIINGO_TOKEN");
    o->user_agent = getenv("INVEST_UA");
    if (!o->user_agent) o->user_agent = "invest/0.1 (uso personal)";
}

static void usage(void)
{
    puts(
"invest " INVEST_VERSION " (" INVEST_BUILD_REV ")\n"
"Apoyo a la construccion de cartera de acciones a largo plazo.\n"
"NO es asesoramiento financiero.\n"
"\n"
"Uso: invest <comando> [opciones]\n"
"\n"
"Comandos:\n"
"  version                  Version y rutas en uso\n"
"  init                     Crea/migra la base de datos\n"
"  fetch <TICKER>...        Descarga precios EOD ajustados y los ingesta\n"
"  list                     Lista instrumentos en la base\n"
"  show <TICKER> [--last N] Muestra las ultimas N barras (por defecto 10)\n"
"  doctor                   Valida integridad de la base de datos\n"
"\n"
"Fundamentales (SEC EDGAR, gratis y sin clave):\n"
"  edgar-sync [--limit N]   Descarga el mapa ticker -> CIK (10.400 emisores)\n"
"  facts <TICKER>...        Descarga y mapea los estados financieros\n"
"  fundamentals <TICKER> [--concept X] [--period Q|A|I] [--asof YYYY-MM-DD]\n"
"                           Serie point-in-time de un concepto\n"
"  concepts                 Lista los conceptos canonicos y sus tags XBRL\n"
"  ficha <TICKER> [--asof YYYY-MM-DD]\n"
"                           Informe completo: margenes, ROIC, valoracion,\n"
"                           crecimiento, Piotroski/Altman/Beneish y reverse DCF\n"
"\n"
"Carga masiva del universo (listas en universo/):\n"
"  fetch --file universo/sp500.txt      Precios de las 500 del S&P\n"
"  facts --file universo/sp500.txt      Cuentas de la SEC\n"
"  profile --file universo/sp500.txt    Sector de cada empresa\n"
"  mark-etf --file universo/etf.txt     Registra los fondos con su coste\n"
"\n"
"Cartera y decisiones:\n"
"  advice [--cash N] [--top N] [--core PCT] [--no-core] [--short] [--html]\n"
"                           QUE COMPRAR, QUE VENDER Y POR QUE. Cruza valoracion,\n"
"                           calidad, momentum, riesgo y crecimiento contra la\n"
"                           MEDIANA DE CADA SECTOR, cuenta el impuesto de cada\n"
"                           venta y escribe el argumento a favor y en contra.\n"
"                           --cash es el dinero que tienes para invertir: con el\n"
"                           te dice CUANTAS acciones comprar de cada cosa.\n"
"                           --core es el %% que va al nucleo indexado (60 por\n"
"                           defecto); --no-core lo desactiva.\n"
"\n"
"Opciones globales:\n"
"  --db <ruta>          Base de datos (data/invest.db)\n"
"  --source <nombre>    yahoo (por defecto, sin cuenta) | tiingo | stooq\n"
"  --token <tok>        Token de Tiingo; tambien $TIINGO_TOKEN\n"
"  --cache <dir>        Directorio de cache HTTP (data/cache)\n"
"  --no-cache           Ignora la cache y fuerza descarga\n"
"  --ua <cadena>        User-Agent \"Nombre email\"; la SEC EXIGE identificarse\n"
"                       (tambien $INVEST_UA)\n"
"  -v, --verbose        Log de depuracion\n"
"  -q, --quiet          Solo avisos y errores\n");
}

/* --------------------------------------------------------------- utils --- */

/* Los informes van a informes/ para no ensuciar la raiz del proyecto. */
static void mkdir_out(void)
{
#if defined(_WIN32)
    _mkdir("informes");
#else
    mkdir("informes", 0755);
#endif
}

/* Expande `--file <lista.txt>` a los tickers que contiene.
 *
 * Cargar 500 empresas escribiendolas en la linea de comandos no es viable, y
 * tener la lista en un fichero de texto la hace revisable y versionable: se ve
 * en un diff que entra y que sale del universo. Formato: un ticker por linea,
 * `#` inicia comentario (tambien al final de la linea).
 *
 * Devuelve un argv nuevo reservado en la arena; el original se conserva. */
static Err expand_ticker_file(Arena *a, int argc, char **argv,
                              int *out_argc, char ***out_argv)
{
    const char *path = NULL;
    for (int i = 0; i < argc; i++)
        if (strcmp(argv[i], "--file") == 0 && i + 1 < argc) { path = argv[i + 1]; break; }

    if (!path) { *out_argc = argc; *out_argv = argv; return OK; }

    FILE *f = fopen(path, "rb");
    if (!f) return err_setf(ERR_IO, "no se puede abrir la lista %s", path);

    size_t cap = 64, n = 0;
    char **out = ARENA_ARR(a, char *, cap);
    if (!out) { fclose(f); return ERR_MEM; }

    /* Lo que no es --file ni su argumento se conserva: asi `fetch --file x.txt
     * --no-cache` sigue funcionando. */
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--file") == 0) { i++; continue; }
        if (n == cap) {
            char **bigger = ARENA_ARR(a, char *, cap * 2);
            if (!bigger) { fclose(f); return ERR_MEM; }
            memcpy(bigger, out, n * sizeof *out);
            out = bigger; cap *= 2;
        }
        out[n++] = argv[i];
    }

    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        /* El ticker acaba en la primera barra; lo que sigue son metadatos que
         * solo le interesan a mark-etf, que lee el fichero por su cuenta. */
        char *bar = strchr(line, '|');
        if (bar) *bar = '\0';
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        char *end = s + strlen(s);
        while (end > s && (end[-1] == '\n' || end[-1] == '\r' ||
                           end[-1] == ' '  || end[-1] == '\t')) *--end = '\0';
        if (!*s) continue;

        if (n == cap) {
            char **bigger = ARENA_ARR(a, char *, cap * 2);
            if (!bigger) { fclose(f); return ERR_MEM; }
            memcpy(bigger, out, n * sizeof *out);
            out = bigger; cap *= 2;
        }
        size_t len = strlen(s) + 1;
        char *copy = (char *)arena_alloc(a, len, 1);
        if (!copy) { fclose(f); return ERR_MEM; }
        memcpy(copy, s, len);
        out[n++] = copy;
    }
    fclose(f);

    *out_argc = (int)n;
    *out_argv = out;
    return OK;
}

static void print_err(const char *ctx, Err e)
{
    const char *m = err_msg();
    if (m && *m) LOG_E("%s: %s (%s)", ctx, m, err_name(e));
    else         LOG_E("%s: %s", ctx, err_name(e));
}

static Err open_db(Db *db, const Options *o)
{
    TRY(db_open(db, o->db_path));
    Err e = db_migrate(db);
    if (e != OK) { db_close(db); return e; }
    return OK;
}

static void http_config_from(HttpConfig *h, const Options *o)
{
    http_default_config(h);
    h->cache_dir  = o->cache_dir;
    h->cache_ttl_secs = o->no_cache ? -1 : o->cache_ttl;
    h->user_agent = o->user_agent;
}

/* ------------------------------------------------------------ comandos --- */

static int cmd_version(const Options *o)
{
    printf("invest %s (%s)\n", INVEST_VERSION, INVEST_BUILD_REV);
    printf("  esquema de BD : v%d\n", DB_SCHEMA_VERSION);
    printf("  base de datos : %s\n", o->db_path);
    printf("  cache HTTP    : %s\n", o->cache_dir);
    printf("  fuente        : %s%s\n", o->source,
           (strcmp(o->source, "tiingo") == 0 && !o->token) ? "  (SIN TOKEN: exporta TIINGO_TOKEN)" : "");
    printf("  user-agent    : %s\n", o->user_agent);
    return 0;
}

static int cmd_init(const Options *o)
{
    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("init", e); return 1; }
    LOG_I("base de datos lista en %s (esquema v%d)", o->db_path, db_schema_version(&db));
    db_close(&db);
    return 0;
}

static int cmd_fetch(const Options *o, int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "fetch: falta el ticker\n"); return 2; }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("fetch", e); return 1; }

    Arena a;
    if (arena_init(&a, 64u << 20, "fetch") != OK) { db_close(&db); return 1; }

    HttpConfig http;
    http_config_from(&http, o);

    enum { SRC_YAHOO, SRC_TIINGO, SRC_STOOQ } src = SRC_YAHOO;
    if      (strcmp(o->source, "stooq")  == 0) src = SRC_STOOQ;
    else if (strcmp(o->source, "tiingo") == 0) src = SRC_TIINGO;
    else if (strcmp(o->source, "yahoo")  != 0) {
        fprintf(stderr, "fuente desconocida: %s (yahoo|tiingo|stooq)\n", o->source);
        arena_free(&a); db_close(&db); return 2;
    }

    int failures = 0;
    for (int i = 0; i < argc; i++) {
        if (argv[i][0] == '-') continue;          /* opciones ya consumidas */
        Validator v;
        validate_init(&v);
        StooqResult r;
        char f[12], l[12];

        if (src == SRC_STOOQ) {
            e = stooq_fetch_daily(&a, &db, &http, argv[i], "us", &v, &r);
        } else if (src == SRC_TIINGO) {
            TiingoResult t;
            e = tiingo_fetch_daily(&a, &db, &http, o->token, argv[i], DATE_INVALID, &v, &t);
            r.rows_parsed = t.rows_parsed; r.rows_written = t.rows_written;
            r.first = t.first; r.last = t.last; r.from_cache = t.from_cache;
        } else {
            YahooResult y;
            e = yahoo_fetch_daily(&a, &db, &http, argv[i], DATE_INVALID, &v, &y);
            r.rows_parsed = y.rows_parsed; r.rows_written = y.rows_written;
            r.first = y.first; r.last = y.last; r.from_cache = y.from_cache;
        }
        if (e != OK) {
            print_err(argv[i], e);
            failures++;
            arena_reset(&a);
            continue;
        }
        LOG_I("%-8s %6lld barras (%s -> %s)  escritas=%lld rechazadas=%lld banderas=%lld%s",
              argv[i], (long long)r.rows_parsed,
              date_format(r.first, f, sizeof f), date_format(r.last, l, sizeof l),
              (long long)r.rows_written, (long long)v.rows_rejected, (long long)v.flags,
              r.from_cache ? "  [cache]" : "");
        arena_reset(&a);
    }

    LOG_D("arena: pico %zu KiB de %zu KiB", a.high_water / 1024, a.cap / 1024);
    arena_free(&a);
    db_close(&db);
    return failures ? 1 : 0;
}

static bool print_instrument(const Instrument *in, void *ud)
{
    Db *db = (Db *)ud;
    Date f = 0, l = 0;
    char fs[12] = "-", ls[12] = "-";
    int64_t n = db_price_count(db, in->id);
    if (db_price_range(db, in->id, &f, &l) == OK) {
        date_format(f, fs, sizeof fs);
        date_format(l, ls, sizeof ls);
    }
    printf("%-10s %-4s %-3s %8lld barras  %s .. %s  %s\n",
           in->ticker, in->currency, in->country, (long long)n, fs, ls, in->status);
    return true;
}

static int cmd_list(const Options *o)
{
    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("list", e); return 1; }
    printf("%-10s %-4s %-3s %8s  %-10s    %-10s %s\n",
           "TICKER", "CCY", "PAI", "N", "DESDE", "HASTA", "ESTADO");
    db_instrument_each(&db, print_instrument, &db);
    db_close(&db);
    return 0;
}

static int cmd_show(const Options *o, int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "show: falta el ticker\n"); return 2; }
    int last = 10;
    for (int i = 1; i + 1 < argc; i++)
        if (strcmp(argv[i], "--last") == 0) last = atoi(argv[i + 1]);
    if (last <= 0) last = 10;

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("show", e); return 1; }

    int64_t id = 0;
    e = db_instrument_id(&db, argv[0], &id);
    if (e != OK) { print_err("show", e); db_close(&db); return 1; }

    Arena a;
    if (arena_init(&a, 32u << 20, "show") != OK) { db_close(&db); return 1; }

    Bar *bars = NULL;
    size_t n = 0;
    e = db_price_load(&db, &a, id, 0, 0, &bars, &n);
    if (e != OK) { print_err("show", e); arena_free(&a); db_close(&db); return 1; }

    size_t from = (n > (size_t)last) ? n - (size_t)last : 0;
    printf("%-10s  %10s %10s %10s %10s %14s\n",
           "FECHA", "APERTURA", "MAXIMO", "MINIMO", "CIERRE", "VOLUMEN");
    char ds[12];
    for (size_t i = from; i < n; i++) {
        printf("%-10s  %10.4f %10.4f %10.4f %10.4f %14lld\n",
               date_format(bars[i].d, ds, sizeof ds),
               bars[i].open, bars[i].high, bars[i].low, bars[i].close,
               (long long)bars[i].volume);
    }
    printf("(%zu barras en total)\n", n);

    arena_free(&a);
    db_close(&db);
    return 0;
}

/* ------------------------------------------------ fundamentales (EDGAR) --- */

static int cmd_edgar_sync(const Options *o, int argc, char **argv)
{
    int limit = 0;
    for (int i = 0; i + 1 < argc; i++)
        if (strcmp(argv[i], "--limit") == 0) limit = atoi(argv[i + 1]);

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("edgar-sync", e); return 1; }

    Arena a;
    if (arena_init(&a, 128u << 20, "edgar") != OK) { db_close(&db); return 1; }

    HttpConfig http;
    http_config_from(&http, o);

    EdgarMapResult r;
    e = edgar_sync_tickers(&a, &db, &http, limit, &r);
    if (e != OK) { print_err("edgar-sync", e); arena_free(&a); db_close(&db); return 1; }

    LOG_I("mapa ticker->CIK: %lld leidos, %lld guardados",
          (long long)r.tickers_seen, (long long)r.tickers_written);
    arena_free(&a);
    db_close(&db);
    return 0;
}

static int cmd_facts(const Options *o, int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "facts: falta el ticker\n"); return 2; }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("facts", e); return 1; }

    /* companyfacts de una empresa grande pasa de 30 MB de JSON. */
    Arena a;
    if (arena_init(&a, 512u << 20, "facts") != OK) { db_close(&db); return 1; }

    HttpConfig http;
    http_config_from(&http, o);

    int failures = 0;
    for (int i = 0; i < argc; i++) {
        if (argv[i][0] == '-') continue;
        EdgarFactsResult r;
        e = edgar_fetch_facts(&a, &db, &http, argv[i], &r);
        if (e != OK) { print_err(argv[i], e); failures++; arena_reset(&a); continue; }

        char f[12], l[12], fl[12];
        LOG_I("%-8s %-32.32s %6lld hechos  %s..%s  ultimo filing %s  conceptos %lld/%lld%s",
              argv[i], r.entity, (long long)r.facts_written,
              date_format(r.first_period, f, sizeof f),
              date_format(r.last_period, l, sizeof l),
              date_format(r.last_filed, fl, sizeof fl),
              (long long)r.concepts_found,
              (long long)(r.concepts_found + r.concepts_missing),
              r.from_cache ? "  [cache]" : "");
        if (r.skipped_dim)
            LOG_D("%s: %lld hechos con dimensiones ignorados", argv[i], (long long)r.skipped_dim);
        arena_reset(&a);
    }

    LOG_D("arena: pico %zu MiB de %zu MiB", a.high_water >> 20, a.cap >> 20);
    arena_free(&a);
    db_close(&db);
    return failures ? 1 : 0;
}

static int cmd_fundamentals(const Options *o, int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "fundamentals: falta el ticker\n"); return 2; }

    const char *concept = "revenue";
    char ptype = PT_ANNUAL;
    Date asof = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--concept") == 0 && i + 1 < argc) concept = argv[++i];
        else if (strcmp(argv[i], "--period") == 0 && i + 1 < argc) ptype = argv[++i][0];
        else if (strcmp(argv[i], "--asof") == 0 && i + 1 < argc) {
            if (date_parse(argv[++i], &asof) != OK) {
                fprintf(stderr, "fecha invalida: %s\n", argv[i]);
                return 2;
            }
        }
    }
    if (!concept_by_name(concept)) {
        fprintf(stderr, "concepto desconocido: %s (usa 'invest concepts')\n", concept);
        return 2;
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("fundamentals", e); return 1; }

    int64_t id = 0;
    e = db_instrument_id(&db, argv[0], &id);
    if (e != OK) { print_err("fundamentals", e); db_close(&db); return 1; }

    Arena a;
    if (arena_init(&a, 32u << 20, "fund") != OK) { db_close(&db); return 1; }

    Fact *f = NULL;
    size_t n = 0;
    e = db_fact_series(&db, &a, id, concept, ptype, asof, &f, &n);
    if (e != OK) { print_err("fundamentals", e); arena_free(&a); db_close(&db); return 1; }

    char ab[12];
    printf("%s  %s  periodo=%c  as-of=%s\n\n", argv[0], concept, ptype,
           asof ? date_format(asof, ab, sizeof ab) : "hoy");
    if (n == 0) {
        puts("(sin datos: prueba otro --period, o ejecuta 'invest facts' para este ticker)");
    } else {
        printf("%-12s %-12s %18s  %-8s %-6s %-6s %s\n",
               "FIN PERIODO", "PUBLICADO", "VALOR", "UNIDAD", "FY", "FP", "TAG XBRL");
        char pe[12], fd[12];
        for (size_t i = 0; i < n; i++) {
            printf("%-12s %-12s %18.2f  %-8s %-6d %-6s %s\n",
                   date_format(f[i].period_end, pe, sizeof pe),
                   date_format(f[i].filed, fd, sizeof fd),
                   f[i].val, f[i].unit, f[i].fy, f[i].fp, f[i].tag);
        }
        printf("\n(%zu periodos)\n", n);
    }

    arena_free(&a);
    db_close(&db);
    return 0;
}

static int cmd_concepts(void)
{
    size_t n = 0;
    const ConceptDef *c = concepts_all(&n);
    printf("%zu conceptos canonicos\n\n", n);
    for (size_t i = 0; i < n; i++) {
        printf("%-20s %-9s %-7s %s\n", c[i].name,
               c[i].kind == CK_INSTANT ? "balance" : "flujo",
               c[i].taxonomy, c[i].desc);
        for (int t = 0; c[i].tags[t]; t++)
            printf("%-20s   %d. %s\n", "", t + 1, c[i].tags[t]);
    }
    return 0;
}

static int cmd_ficha(const Options *o, int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "ficha: falta el ticker\n"); return 2; }

    Date asof = 0;
    char html_path[512] = "";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--asof") == 0 && i + 1 < argc) {
            if (date_parse(argv[++i], &asof) != OK) {
                fprintf(stderr, "fecha invalida: %s\n", argv[i]);
                return 2;
            }
        } else if (strcmp(argv[i], "--html") == 0) {
            /* Sin ruta explicita se guarda en informes/ con el nombre del
             * ticker: lo habitual es querer el fichero, no elegir su nombre. */
            if (i + 1 < argc && argv[i + 1][0] != '-')
                snprintf(html_path, sizeof html_path, "%s", argv[++i]);
            else {
                mkdir_out();
                snprintf(html_path, sizeof html_path, "informes/ficha_%s.html", argv[0]);
            }
        }
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("ficha", e); return 1; }

    Arena a;
    if (arena_init(&a, 128u << 20, "ficha") != OK) { db_close(&db); return 1; }

    Ficha f;
    e = ficha_build(&a, &db, argv[0], asof, &f);
    if (e != OK) { print_err("ficha", e); arena_free(&a); db_close(&db); return 1; }

    ficha_print(&f);

    if (html_path[0]) {
        if (report_ficha_html(&a, &f, html_path) == OK)
            LOG_I("informe HTML: %s", html_path);
        else print_err("html", ERR_IO);
    }

    arena_free(&a);
    db_close(&db);
    return 0;
}

/* ------------------------------------------------- universo y screener --- */

static int cmd_profile(const Options *o, int argc, char **argv)
{
    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("profile", e); return 1; }

    Arena a;
    if (arena_init(&a, 64u << 20, "profile") != OK) { db_close(&db); return 1; }
    HttpConfig http;
    http_config_from(&http, o);

    /* Sin tickers explicitos, se completa el sector de todo lo que haya. */
    char sector[64];
    int fails = 0, done = 0;
    if (argc > 0) {
        for (int i = 0; i < argc; i++) {
            if (argv[i][0] == '-') continue;
            e = edgar_fetch_profile(&a, &db, &http, argv[i], sector, sizeof sector);
            if (e != OK) { print_err(argv[i], e); fails++; }
            else { LOG_I("%-8s %s", argv[i], sector); done++; }
            arena_reset(&a);
        }
    } else {
        LOG_I("completando sector de todos los instrumentos con precios...");
        char (*tk)[24] = NULL;
        size_t n = 0;
        if (db_instrument_tickers_with_prices(&db, &a, &tk, &n) == OK) {
            for (size_t i = 0; i < n; i++) {
                e = edgar_fetch_profile(&a, &db, &http, tk[i], sector, sizeof sector);
                if (e != OK) { LOG_W("%s: %s", tk[i], err_msg()); fails++; }
                else done++;
            }
        }
    }
    LOG_I("sectores asignados: %d   fallos: %d", done, fails);

    arena_free(&a);
    db_close(&db);
    return fails && !done ? 1 : 0;
}

static int cmd_screen(const Options *o, int argc, char **argv)
{
    int top = 25;
    bool explain = false;
    Date asof = 0;
    const char *bench = "SPY";
    UniverseFilters filters;
    universe_default_filters(&filters);
    char html_path[512] = "";

    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--html") == 0) {
            if (i + 1 < argc && argv[i + 1][0] != '-')
                snprintf(html_path, sizeof html_path, "%s", argv[++i]);
            else { mkdir_out(); snprintf(html_path, sizeof html_path, "informes/screener.html"); }
        }
        else if (strcmp(argv[i], "--top") == 0 && i + 1 < argc) top = atoi(argv[++i]);
        else if (strcmp(argv[i], "--explain") == 0) explain = true;
        else if (strcmp(argv[i], "--all") == 0) top = 0;
        else if (strcmp(argv[i], "--bench") == 0 && i + 1 < argc) bench = argv[++i];
        else if (strcmp(argv[i], "--min-cap") == 0 && i + 1 < argc)
            filters.min_market_cap = atof(argv[++i]) * 1e9;
        else if (strcmp(argv[i], "--min-volume") == 0 && i + 1 < argc)
            filters.min_dollar_volume = atof(argv[++i]) * 1e6;
        else if (strcmp(argv[i], "--include-financials") == 0)
            filters.exclude_own_model = false;
        else if (strcmp(argv[i], "--asof") == 0 && i + 1 < argc) {
            if (date_parse(argv[++i], &asof) != OK) {
                fprintf(stderr, "fecha invalida: %s\n", argv[i]);
                return 2;
            }
        }
    }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("screen", e); return 1; }

    Arena a;
    if (arena_init(&a, 512u << 20, "screen") != OK) { db_close(&db); return 1; }

    Universe u;
    e = universe_build(&a, &db, asof, &filters, bench, &u);
    if (e != OK) { print_err("screen", e); arena_free(&a); db_close(&db); return 1; }

    FactorWeights w;
    factor_default_weights(&w);

    FactorScore *fs = NULL;
    if (u.n_cand > 0) {
        fs = ARENA_ARR(&a, FactorScore, u.n_cand);
        if (!fs) { arena_free(&a); db_close(&db); return 1; }
        e = factor_score_all(&a, u.cand, u.n_cand, &w, fs);
        if (e != OK) { print_err("screen", e); arena_free(&a); db_close(&db); return 1; }
    }

    screen_print(&u, fs, &w, top, explain, asof);

    if (html_path[0]) {
        if (report_screen_html(&a, &u, fs, &w, top, asof, html_path) == OK)
            LOG_I("informe HTML: %s", html_path);
        else print_err("html", ERR_IO);
    }

    LOG_D("arena: pico %zu MiB", a.high_water >> 20);
    arena_free(&a);
    db_close(&db);
    return 0;
}

static int cmd_score(const Options *o, int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "score: falta el ticker\n"); return 2; }

    Date asof = 0;
    for (int i = 1; i + 1 < argc; i++)
        if (strcmp(argv[i], "--asof") == 0 && date_parse(argv[i + 1], &asof) != OK) {
            fprintf(stderr, "fecha invalida: %s\n", argv[i + 1]);
            return 2;
        }

    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("score", e); return 1; }

    Arena a;
    if (arena_init(&a, 512u << 20, "score") != OK) { db_close(&db); return 1; }

    UniverseFilters filters;
    universe_default_filters(&filters);
    Universe u;
    e = universe_build(&a, &db, asof, &filters, "SPY", &u);
    if (e != OK || u.n_cand == 0) {
        print_err("score", e != OK ? e : ERR_NOTFOUND);
        arena_free(&a); db_close(&db); return 1;
    }

    FactorWeights w;
    factor_default_weights(&w);
    FactorScore *fs = ARENA_ARR(&a, FactorScore, u.n_cand);
    if (!fs || factor_score_all(&a, u.cand, u.n_cand, &w, fs) != OK) {
        arena_free(&a); db_close(&db); return 1;
    }

    int found = 0;
    for (size_t i = 0; i < u.n_cand; i++) {
        if (strcmp(u.cand[i].ticker, argv[0]) != 0) continue;
        printf("\nEl score es CROSS-SECTIONAL: los percentiles son contra los otros\n"
               "%zu candidatos del universo, dentro del mismo sector.\n", u.n_cand);
        screen_explain_one(&u.cand[i], &fs[i]);
        found = 1;
        break;
    }
    if (!found)
        printf("\n%s no esta en el universo: o no pasa los filtros duros, o le faltan\n"
               "datos. Ejecuta 'invest screen' para ver el desglose de descartes.\n", argv[0]);

    arena_free(&a);
    db_close(&db);
    return found ? 0 : 1;
}

/* Convierte "123.45" a céntimos sin pasar por double en el resultado final:
 * el redondeo de un double a céntimos es justo donde aparecen los descuadres. */
/* La linea de comandos tenia su propio parser con el MISMO fallo que la
 * ventana: "1.000" daba un euro porque strtod para en el punto. Ahora las dos
 * usan money_parse, que entiende los formatos espanol e ingles. */
static Cents parse_money(const char *s, bool *ok)
{
    return money_parse(s, ok);
}

#include "cmd_tx.inc"
#include "cmd_portfolio.inc"
#include "cmd_rebalance.inc"
#include "cmd_backtest.inc"
#include "cmd_mark.inc"
#include "cmd_broker.inc"
#include "cmd_holdings.inc"
#include "cmd_advice.inc"

static int cmd_doctor(const Options *o)
{
    Db db;
    Err e = open_db(&db, o);
    if (e != OK) { print_err("doctor", e); return 1; }

    printf("esquema           : v%d (esperado v%d)\n", db_schema_version(&db), DB_SCHEMA_VERSION);
    e = db_exec(&db, "PRAGMA integrity_check;");
    printf("integridad SQLite : %s\n", e == OK ? "OK" : "FALLO");
    e = db_exec(&db, "PRAGMA foreign_key_check;");
    printf("claves foraneas   : %s\n", e == OK ? "OK" : "FALLO");
    printf("anomalias de datos: %lld registradas en data_issue\n",
           (long long)db_issue_count(&db));
    puts("\n(usa 'sqlite3 data/invest.db \"SELECT kind,COUNT(*) FROM data_issue GROUP BY 1\"'"
         " para el desglose)");

    db_close(&db);
    return e == OK ? 0 : 1;
}

/* ---------------------------------------------------------------- main --- */

int main(int argc, char **argv)
{
    Options o;
    options_default(&o);

    /* Separa opciones globales de los argumentos del comando. */
    char *rest[64];
    int nrest = 0;
    const char *cmd = NULL;

    for (int i = 1; i < argc; i++) {
        const char *s = argv[i];
        if (strcmp(s, "--db") == 0 && i + 1 < argc)          o.db_path = argv[++i];
        else if (strcmp(s, "--cache") == 0 && i + 1 < argc)  o.cache_dir = argv[++i];
        else if (strcmp(s, "--ua") == 0 && i + 1 < argc)     o.user_agent = argv[++i];
        else if (strcmp(s, "--source") == 0 && i + 1 < argc) o.source = argv[++i];
        else if (strcmp(s, "--token") == 0 && i + 1 < argc)  o.token = argv[++i];
        else if (strcmp(s, "--no-cache") == 0)               o.no_cache = true;
        else if (strcmp(s, "-v") == 0 || strcmp(s, "--verbose") == 0) o.verbose = true;
        else if (strcmp(s, "-q") == 0 || strcmp(s, "--quiet") == 0)   log_set_level(LOG_WARN);
        else if (strcmp(s, "-h") == 0 || strcmp(s, "--help") == 0)    { usage(); return 0; }
        else if (!cmd)                                       cmd = s;
        else if (nrest < (int)(sizeof rest / sizeof *rest))  rest[nrest++] = argv[i];
    }

    if (o.verbose) log_set_level(LOG_DEBUG);
    if (!cmd) { usage(); return 2; }

    log_open_file(o.log_path);   /* si falla, seguimos sólo con stderr */

    /* `rest` es un array fijo; la expansion de --file devuelve otro puntero,
     * asi que el dispatch trabaja sobre `args`. */
    char **args = rest;
    int    nargs = nrest;

    /* Los tres comandos de carga masiva aceptan `--file lista.txt`. */
    Arena argarena;
    bool argarena_ok = false;
    if (strcmp(cmd, "fetch") == 0 || strcmp(cmd, "facts") == 0 ||
        strcmp(cmd, "profile") == 0) {
        if (arena_init(&argarena, 4u << 20, "args") == OK) {
            argarena_ok = true;
            int xargc = 0; char **xargv = NULL;
            if (expand_ticker_file(&argarena, nrest, rest, &xargc, &xargv) == OK) {
                nargs = xargc; args = xargv;
            } else {
                print_err(cmd, ERR_IO);
                arena_free(&argarena);
                log_close();
                return 1;
            }
        }
    }

    int rc;
    if      (strcmp(cmd, "version") == 0) rc = cmd_version(&o);
    else if (strcmp(cmd, "init")    == 0) rc = cmd_init(&o);
    else if (strcmp(cmd, "fetch")   == 0) rc = cmd_fetch(&o, nargs, args);
    else if (strcmp(cmd, "list")    == 0) rc = cmd_list(&o);
    else if (strcmp(cmd, "show")    == 0) rc = cmd_show(&o, nargs, args);
    else if (strcmp(cmd, "doctor")  == 0) rc = cmd_doctor(&o);
    else if (strcmp(cmd, "edgar-sync")   == 0) rc = cmd_edgar_sync(&o, nargs, args);
    else if (strcmp(cmd, "facts")        == 0) rc = cmd_facts(&o, nargs, args);
    else if (strcmp(cmd, "fundamentals") == 0) rc = cmd_fundamentals(&o, nargs, args);
    else if (strcmp(cmd, "concepts")     == 0) rc = cmd_concepts();
    else if (strcmp(cmd, "ficha")        == 0) rc = cmd_ficha(&o, nargs, args);
    else if (strcmp(cmd, "profile")      == 0) rc = cmd_profile(&o, nargs, args);
    else if (strcmp(cmd, "screen")       == 0) rc = cmd_screen(&o, nargs, args);
    else if (strcmp(cmd, "score")        == 0) rc = cmd_score(&o, nargs, args);
    else if (strcmp(cmd, "tx")           == 0) rc = cmd_tx(&o, nargs, args);
    else if (strcmp(cmd, "portfolio")    == 0) rc = cmd_portfolio(&o, nargs, args);
    else if (strcmp(cmd, "tax-report")   == 0) rc = cmd_tax_report(&o, nargs, args);
    else if (strcmp(cmd, "mark-etf")     == 0) rc = cmd_mark_etf(&o, nargs, args);
    else if (strcmp(cmd, "broker")       == 0) rc = cmd_broker(&o, nargs, args);
    else if (strcmp(cmd, "holdings")     == 0) rc = cmd_holdings(&o, nargs, args);
    else if (strcmp(cmd, "advice")       == 0) rc = cmd_advice(&o, nargs, args);
    else if (strcmp(cmd, "rebalance")    == 0) rc = cmd_rebalance(&o, nargs, args);
    else if (strcmp(cmd, "backtest")     == 0) rc = cmd_backtest(&o, nargs, args);
    else { fprintf(stderr, "comando desconocido: %s\n\n", cmd); usage(); rc = 2; }

    if (argarena_ok) arena_free(&argarena);
    http_global_cleanup();
    log_close();
    return rc;
}
