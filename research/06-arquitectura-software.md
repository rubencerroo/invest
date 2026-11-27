# 06 — Arquitectura del software

## 1. ¿C? Sí, pero con matices

Pediste C y es una elección defendible. Seamos honestos sobre dónde gana y dónde estorba:

**Donde C es claramente bueno aquí**
- Motor de cálculo: covarianzas, optimizadores, backtest sobre 5,5 M de filas. Un backtest
  de 20 años × 1.100 activos × rebalanceo mensual en C corre en segundos; en Python puro,
  en minutos u horas.
- Un `.exe` de 2 MB sin runtime, sin instalador, sin entorno virtual que se rompa en 6 meses.
- Determinismo y control total sobre la aritmética en coma flotante → backtests reproducibles
  bit a bit. Esto no es un detalle menor.
- Código auditable: puedes leer exactamente qué se calcula. En un sistema que maneja tu dinero,
  eso vale.

**Donde C va a dolerte**
- HTTP + TLS + JSON: resuelto con libcurl + cJSON, pero es verboso.
- Parsing de XBRL de EDGAR: JSON grande y anidado; en C es trabajo, en Python son 20 líneas.
- Iterar sobre el modelo (probar 5 variantes de score un martes por la tarde): compilar y
  reescribir en C es fricción, y esa fricción hará que pruebes menos ideas.
- Gráficos: en C no hay matplotlib.

**Arquitectura recomendada (híbrida pragmática, sin traicionar el requisito):**

```
┌───────────────────────────────────────────────────────┐
│  invest.exe  — C99, un solo binario                   │
│  ├── núcleo de cálculo (métricas, riesgo, optimizador)│
│  ├── motor de backtest                                │
│  ├── ingesta (libcurl + cJSON) y SQLite               │
│  └── CLI + generador de informes HTML                 │
└───────────────────────────────────────────────────────┘
          │                                   ▲
          │ escribe                           │ (opcional)
          ▼                                   │
     SQLite  ◄── scripts Python de análisis exploratorio
                 (sólo para explorar/graficar, NO en el camino crítico)
```

La regla: **todo lo que decide va en C**. Python, si lo usas, es sólo un visor sobre la misma
base de datos. Así el `.exe` es autosuficiente y no hay dos implementaciones del mismo cálculo.

---

## 2. Stack concreto

| Pieza | Elección | Por qué |
|---|---|---|
| Lenguaje | **C99** (o C11 para `_Generic`/atómicos) | Portable, estable |
| Compilador | **MinGW-w64 / GCC** vía MSYS2, o MSVC | GCC da mejor compatibilidad POSIX; MSVC mejor integración Windows |
| Build | **CMake** + Ninja | Multiplataforma, no ata a un IDE |
| HTTP/TLS | **WinHTTP** (implementado) · libcurl si se sale de Windows | WinHTTP va en el propio Windows: `.exe` sin DLLs que distribuir ni build estático de OpenSSL. La interfaz de `http.h` es neutra, cambiar a libcurl no toca a los llamantes |
| JSON | **cJSON** o **jsmn** | cJSON: DOM cómodo. jsmn: cero-alloc, para ficheros enormes de EDGAR |
| CSV | propio (~150 líneas) | Trivial, evita dependencia |
| BD | **SQLite3** (amalgamación, 1 fichero .c) | Se compila dentro del binario. Sin servidor, transaccional, rápido |
| Álgebra lineal | propio + opcionalmente **OpenBLAS/LAPACK** | Para N ≤ 100 el código propio (Cholesky, Jacobi) basta y sobra |
| Fechas | propio (días julianos) | Evita líos de zona horaria; los mercados operan en fechas, no en instantes |
| Tests | **Unity** o asserts propios | Imprescindible: ver §5 |
| Informes | Generación de HTML + SVG desde C | Un HTML autocontenido con SVG inline es un informe excelente, sin dependencias |
| UI (fase 3) | **Dear ImGui** (C++) o Win32 nativo, o servir el HTML en un webview | Sólo si la CLI se queda corta |
| Logging | propio, con niveles y a fichero | Auditoría de decisiones |

**Números en coma flotante:** usar `double` en todo el cálculo. Para **dinero y cantidades de
acciones en la contabilidad de cartera, usar enteros de 64 bits en céntimos/milésimas**,
nunca `double`. Mezclar los dos mundos es la causa clásica de descuadres de un céntimo que
luego rompen la conciliación fiscal.

---

## 3. Módulos

```
invest/
├── CMakeLists.txt
├── src/
│   ├── main.c                 # dispatcher de comandos CLI
│   ├── core/
│   │   ├── mem.c/h            # arena allocator (ver §4)
│   │   ├── vec.c/h            # arrays dinámicos genéricos
│   │   ├── date.c/h           # día juliano, calendario de mercado, festivos
│   │   ├── str.c/h            # string builder, slices
│   │   ├── log.c/h
│   │   └── err.h              # códigos de error, macros TRY/CHECK
│   ├── data/
│   │   ├── db.c/h             # capa SQLite: esquema, migraciones, prepared stmts
│   │   ├── http.c/h           # wrapper libcurl: reintentos, rate limit, caché en disco
│   │   ├── json.c/h           # wrapper cJSON con accesos seguros
│   │   ├── src_edgar.c/h      # adaptador SEC EDGAR (+ mapeo de conceptos XBRL)
│   │   ├── src_stooq.c/h      # adaptador precios CSV
│   │   ├── src_tiingo.c/h
│   │   ├── src_ecb.c/h        # tipos de cambio
│   │   ├── normalize.c/h      # proveedor → esquema canónico
│   │   └── validate.c/h       # reglas de calidad de datos
│   ├── analytics/
│   │   ├── returns.c/h        # series de retornos, ajuste por splits/dividendos
│   │   ├── stats.c/h          # media, MAD, percentiles, winsorize, z-score
│   │   ├── risk.c/h           # σ, EWMA, beta, VaR/CVaR, drawdown, bootstrap
│   │   ├── cov.c/h            # covarianza muestral + Ledoit-Wolf shrinkage
│   │   ├── fundamentals.c/h   # ROIC, FCF, márgenes, accruals, CAGR
│   │   ├── scores.c/h         # Piotroski, Altman, Beneish, Magic Formula
│   │   └── valuation.c/h      # múltiplos, DCF, reverse DCF, sensibilidad
│   ├── model/
│   │   ├── universe.c/h       # carga y filtros duros
│   │   ├── factor.c/h         # sub-scores, normalización sectorial, score compuesto
│   │   ├── optimize.c/h       # 1/N, inv-vol, risk parity, Markowitz, HRP
│   │   ├── cluster.c/h        # distancia de correlación + linkage jerárquico (para HRP)
│   │   └── rules.c/h          # reglas de compra/venta/rebalanceo, histéresis, bandas
│   ├── portfolio/
│   │   ├── book.c/h           # posiciones, operaciones, dividendos, comisiones
│   │   ├── lots.c/h           # lotes FIFO, coste medio, plusvalía latente/realizada
│   │   ├── perf.c/h           # TWR, TIR (Newton-Raphson), atribución
│   │   └── tax_es.c/h         # IRPF, retenciones, regla 2 meses, modelo de coste fiscal
│   ├── backtest/
│   │   ├── engine.c/h         # bucle temporal, point-in-time, rebalanceo
│   │   ├── costs.c/h          # comisiones, spread, slippage, FX
│   │   └── metrics.c/h        # CAGR, Sharpe, MaxDD, turnover, deflated Sharpe
│   └── report/
│       ├── html.c/h           # plantillas + escape
│       ├── svg.c/h            # líneas, barras, heatmap de correlaciones
│       └── csv.c/h
├── tests/
├── config/invest.ini
└── data/invest.db             # (no versionar)
```

---

## 4. Decisiones técnicas concretas

### Gestión de memoria: arena allocator
Todo el cálculo de una ejecución es "cargar datos → calcular → escribir informe → salir".
Ese patrón encaja perfecto con un **arena**: reservas un bloque grande, asignas con un puntero
que avanza, y liberas todo de golpe al final. Elimina el 90% de los bugs de memoria de C y es
más rápido que `malloc`.

```c
typedef struct { char *base; size_t cap, used; } Arena;
void *arena_alloc(Arena *a, size_t n, size_t align);
void  arena_reset(Arena *a);
```
Arenas por ámbito: una global de la app, una por ticker procesado (se resetea en cada
iteración del bucle), una por paso del backtest.

### Errores
Nada de `exit()` en librería. Convención uniforme:
```c
typedef enum { OK=0, ERR_IO, ERR_HTTP, ERR_PARSE, ERR_DATA, ERR_MATH, ERR_CONFIG } Err;
#define TRY(x) do { Err _e=(x); if(_e) return _e; } while(0)
```
Y un contexto de error global con mensaje legible para la CLI.

### Datos faltantes
Los NaN son inevitables en fundamentales. Usar `NAN` de `<math.h>` explícitamente y funciones
que los ignoran (`nanmean`, `nanpercentile`), **nunca sustituir por 0** — un ROIC de 0 y un
ROIC desconocido son cosas distintas y confundirlos corrompe los rankings silenciosamente.

### Concurrencia
No hace falta al principio. Si el backtest se hace lento, paralelizar por ticker en la fase de
cálculo de métricas con `pthreads` / Win32 threads o simplemente OpenMP (`#pragma omp
parallel for`) es trivial porque cada ticker es independiente. **SQLite: una conexión por hilo
o serializa los accesos.**

### Reproducibilidad
- Semilla fija y PRNG propio (xoshiro256++) para los bootstraps. No usar `rand()`.
- Compilar **sin** `-ffast-math`. La reproducibilidad vale más que el 3% de velocidad.
- `-O2 -Wall -Wextra -Wconversion -Wshadow -fno-strict-aliasing`.
- Cada informe estampa: versión del binario (hash git), fecha, hash del snapshot de datos,
  y el fichero de configuración completo usado.

---

## 5. Testing (no negociable)

Un bug en un sistema de análisis financiero no explota: **produce un número plausible y
equivocado**, y tú actúas sobre él. Por eso:

1. **Tests unitarios con valores conocidos a mano** para toda `analytics/`:
   un Sharpe, un drawdown, un XIRR, un Piotroski calculados en papel/Excel y fijados como
   referencia.
2. **Property-based / invariantes:**
   - `Σ CTR_i == σ_p` (dentro de 1e-9)
   - la matriz de covarianzas debe ser semidefinida positiva (Cholesky no falla)
   - los pesos suman 1 y respetan los límites
   - TWR encadenado == TWR calculado de una vez
   - FIFO: suma de lotes == posición total, siempre
3. **Golden files:** un dataset sintético pequeño y determinista, con la salida completa del
   backtest fijada. Cualquier cambio que la altere debe ser intencional.
4. **Test de fugas de futuro** (el más importante): un test que corre el backtest con los datos
   fundamentales *retrasados artificialmente 1 año extra*. Si el rendimiento no cae, hay
   look-ahead bias en alguna parte.
5. Valgrind / ASan+UBSan en CI.

---

## 6. Interfaz

**Fase 1–2: CLI + informes HTML.** Es lo correcto: rápido de construir, scriptable, y el
informe HTML es mejor visualización de la que harías con una GUI casera.

```
invest update                     # descarga incremental de datos
invest screen --universe sp500 --top 30 --report out/screen.html
invest score AAPL --explain       # desglose de todos los sub-scores y métricas
invest portfolio show
invest portfolio risk --report out/risk.html
invest rebalance --cash 5000 --dry-run
invest backtest --from 2005-01-01 --to 2025-12-31 --strategy config/v1.ini
invest tax-report --year 2026
invest doctor                     # valida integridad de la base de datos
```

**Fase 3 (opcional): GUI.** Dear ImGui si quieres algo inmediato y con gráficos interactivos;
o un webview embebido que muestre el HTML que ya generas. No empezar por aquí.

### Lo que se implementó al final (2026-09-18)

**Win32 puro con controles comunes**, no Dear ImGui ni webview. El motivo decidió solo:
el resto del proyecto es un `.exe` que se copia y funciona, sin DLLs que distribuir ni
runtimes que se rompan en seis meses. Meter un framework gráfico habría tirado por
tierra esa propiedad justo en la última fase. Pestañas, listas y barra de estado vienen
en el propio Windows, y `invest-gui.exe` sólo enlaza contra DLLs del sistema.

Dos reglas de diseño que conviene no romper:

1. **El hilo de la ventana nunca calcula.** Un backtest tarda minuto y medio; en el hilo
   de la interfaz Windows lo daría por colgado y pintaría la ventana en blanco. Todo va
   a un hilo de trabajo que informa por mensajes, con su propia conexión a SQLite.
2. **La GUI no reimplementa nada.** Llama a las mismas funciones que la CLI. Si un
   número saliera distinto en una y otra, sería un bug, no una variante.

Y los informes HTML son de un solo fichero, sin JavaScript y sin CDN: CSS y SVG en
línea. Los gráficos (línea, barras, heatmap) se generan a mano, unas 300 líneas de C.
No hace falta una librería para dibujar una línea con ejes, y meterla ataría el proyecto
a que esa librería siga existiendo dentro de diez años.
