# invest

Sistema de apoyo a la construcción de una cartera de acciones a **largo plazo**.
Núcleo en C99/C11, un solo `.exe`, sin runtime ni dependencias que se rompan.

**Esto no es asesoramiento financiero.** Es una herramienta de análisis y control de riesgo:
propone y explica, nunca ejecuta órdenes. Ver [`research/`](research/00-INDICE.md) para el
diseño completo y [`research/10-riesgos-y-limitaciones.md`](research/10-riesgos-y-limitaciones.md)
para lo que puede salir mal.

## Estado: fases 0 a 5 completas (con interfaz gráfica)

| Módulo | Estado |
|---|---|
| `core/` arena, fechas, log, errores, vec | ✅ |
| `data/db` SQLite con esquema versionado y migraciones | ✅ v1 |
| `data/http` WinHTTP + reintentos + backoff + caché en disco | ✅ |
| `data/csv` parser CSV (comillas, CRLF, campos vacíos) | ✅ |
| `data/validate` reglas de calidad en la ingesta | ✅ |
| `data/json` parser JSON DOM sobre arena (UTF-8, escapes, suplentes) | ✅ |
| `data/src_yahoo` precios EOD ajustados, **sin cuenta** | ✅ por defecto |
| `data/src_tiingo` precios EOD ajustados (requiere token) | ✅ alternativa |
| `data/src_stooq` precios EOD (sin ajustar) | ⚠️ bloqueado por anti-bot |
| `data/concepts` mapeo US-GAAP → 41 conceptos canónicos, por prioridad | ✅ |
| `data/src_edgar` companyfacts XBRL con fecha de publicación | ✅ |
| `db` esquema v2: fundamentales **point-in-time** con reexpresiones | ✅ |
| `analytics/stats` estadística robusta (MAD, winsorize, CAGR, tendencias) | ✅ |
| `analytics/fundamentals` alineado, Q4 y TTM derivados, 30+ métricas | ✅ |
| `analytics/scores` Piotroski, Altman Z, Beneish M, Magic Formula | ✅ |
| `analytics/valuation` múltiplos, DCF y **reverse DCF** | ✅ |
| `report/ficha` informe completo de empresa | ✅ |
| `data/sectors` clasificación sectorial vía código SIC de EDGAR | ✅ |
| `analytics/risk` volatilidad, EWMA, beta, drawdown, VaR/CVaR, momentum 12-1 | ✅ |
| `model/universe` filtros duros con motivo de descarte | ✅ |
| `model/factor` score multifactor cross-sectional por sector, con vetos | ✅ |
| `report/screen` ranking y desglose por empresa | ✅ |
| `portfolio/lots` contabilidad por lotes **FIFO** (obligatorio en España) | ✅ |
| `portfolio/book` operaciones, posiciones reconstruidas, fiscalidad anual | ✅ |
| `analytics/cov` covarianza + **shrinkage de Ledoit-Wolf** + test de PSD | ✅ |
| `report/portfolio` contribución al riesgo, correlaciones, exposiciones | ✅ |
| `model/optimize` 1/N, inverse-vol, risk parity, Markowitz, **HRP** | ✅ |
| `portfolio/tax_es` escala del ahorro, regla de 2 meses, ITF, retenciones | ✅ |
| `model/rules` bandas, histéresis y propuesta de órdenes | ✅ |
| `report/rebalance` plan de órdenes y comparativa de métodos | ✅ |
| `backtest/costs` comisiones, spread, divisa, ITF, multiplicador de estrés | ✅ |
| `backtest/engine` simulación point-in-time con FIFO e impuestos reales | ✅ |
| `backtest/metrics` CAGR, Sharpe, drawdown, **Deflated Sharpe** | ✅ |
| `report/backtest` informe, walk-forward y batería de robustez | ✅ |
| `report/html` + `report/reports` informes HTML autocontenidos con SVG | ✅ |
| `gui/` interfaz nativa Win32 (`invest-gui.exe`) | ✅ |
| Tests (2.966 comprobaciones, 0 fallos) | ✅ |

## Cómo se usa

**Con interfaz gráfica:** doble clic en `invest.bat` (o ejecutar `build\invest-gui.exe`).
Cinco pestañas — Cartera, Screener, Ficha, Rebalanceo, Backtest— cada una con su botón.
Al calcular, la tabla se rellena en la ventana y **se abre el informe HTML en el
navegador**. Los cálculos largos van en un hilo aparte: la ventana no se congela.

**Desde la línea de comandos:** cualquier comando acepta `--html` y deja el informe en
`informes/`.

```bash
./build/invest.exe ficha AAPL --html
./build/invest.exe portfolio risk --html
./build/invest.exe screen --top 25 --html
./build/invest.exe rebalance --cash 5000 --html
./build/invest.exe backtest --from 2019-01-02 --html
```

Los informes HTML son **un solo fichero, sin JavaScript y sin conexion**: CSS y graficos
SVG en línea. El que guarde hoy se verá igual dentro de diez años, que es lo que se
quiere de un registro de decisiones de inversion.

## El resultado del backtest

Con el universo de prueba (48 empresas, 2019-2026), la estrategia **pierde contra el
índice**: 12,14% frente al 15,64% del S&P 500 comprado y no tocado, con un
information ratio de −0,29.

La primera versión daba 9,25% con un 239% de rotación anual. La batería de robustez
señaló que rebalancear menos mejoraba el resultado, y al añadir la **histéresis de
selección** que el diseño ya prescribía (mantener una posición mientras siga siendo
razonable, en vez de venderla al salir del top N) la rotación cayó al 88% y el CAGR
subió casi tres puntos. Ninguna mejora del modelo: sencillamente dejar de rotar.

Ese es el entregable de la fase 4 y es un resultado útil, no un fracaso: el sistema
ha servido para descartar una estrategia antes de invertir dinero real en ella. Ver
[`research/07`](research/07-backtesting-y-validacion.md) §6.

Siguiente: **fase 5** — operativa diaria, alertas e informes HTML. Y, si el backtest
merece otra vuelta, reducir la rotación antes que tocar el modelo.

## Compilar

Requiere [MSYS2](https://www.msys2.org/) con el toolchain UCRT64:

```bash
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-sqlite3
```

```bash
scripts/build.sh          # release + tests
scripts/build.sh debug    # con ASan/UBSan y -Werror
```

## Uso

```bash
./build/invest.exe init            # crea/migra la base de datos (no requiere cuenta)
./build/invest.exe fetch AAPL MSFT KO
./build/invest.exe list
./build/invest.exe show AAPL --last 20
./build/invest.exe doctor

# fundamentales (SEC EDGAR: gratis, sin clave, pero EXIGE identificarse)
export INVEST_UA="Tu Nombre tu@email.com"
./build/invest.exe edgar-sync                      # mapa ticker -> CIK, 10.422 emisores
./build/invest.exe facts AAPL KO
./build/invest.exe fundamentals AAPL --concept revenue --period A
./build/invest.exe fundamentals AAPL --concept revenue --period A --asof 2012-01-01
./build/invest.exe concepts

# la ficha completa: el entregable de la fase 1
./build/invest.exe ficha AAPL
./build/invest.exe ficha AAPL --asof 2019-06-30    # como se veia entonces

# screener (fase 2)
./build/invest.exe profile                  # sector via SIC, una vez por ticker
./build/invest.exe screen --top 20
./build/invest.exe screen --top 10 --explain
./build/invest.exe screen --asof 2019-06-30 # el ranking que habrias visto entonces
./build/invest.exe score UNP                # desglose de una empresa

# cartera real (fase 2)
./build/invest.exe tx add DEPOSIT --price 10000 --date 2024-01-02
./build/invest.exe tx add BUY --ticker MSFT --date 2024-01-15 --qty 10 --price 390.50 --fees 1.50
./build/invest.exe tx add DIV --ticker KO --date 2024-07-01 --price 276 --tax 41.40
./build/invest.exe portfolio          # posiciones y resultado
./build/invest.exe portfolio risk     # de donde viene el riesgo de verdad
./build/invest.exe tax-report --year 2025

# construccion de cartera (fase 3)
./build/invest.exe rebalance --compare              # 1/N vs invvol vs HRP...
./build/invest.exe rebalance --cash 5000 --method hrp --top 15
./build/invest.exe rebalance --no-sells             # solo con el dinero nuevo
```

`rebalance` **propone**, nunca ejecuta: el sistema no se conecta a ningún broker.

```bash
# backtest (fase 4)
./build/invest.exe backtest --from 2019-01-02 --to 2026-09-01 --top 10
./build/invest.exe backtest --robustness      # intenta matar la estrategia
./build/invest.exe backtest --walk-forward    # tramos independientes
./build/invest.exe backtest --random          # control: senal aleatoria
```

`--asof` es la pieza central: responde "qué se sabía en esta fecha", resolviendo
reexpresiones posteriores. Sin eso no hay backtest honesto (ver `research/07`).

Opciones globales: `--db`, `--source yahoo|tiingo|stooq`, `--token`, `--cache`,
`--no-cache`, `--ua`, `-v`, `-q`.

Para usar Tiingo en vez de Yahoo: `export TIINGO_TOKEN=xxx` y `--source tiingo`.

## Decisiones de diseño que conviene conocer

- **Arena allocator**: se reserva en bloque y se libera de golpe. Sin `free` disperso.
- **NaN, nunca 0, para dato ausente.** Un ROIC desconocido y un ROIC de 0 son cosas
  distintas; confundirlos corrompe los rankings en silencio.
- **Dinero en enteros de 64 bits** (céntimos) en la contabilidad; `double` sólo en cálculo.
- **FIFO, no coste medio.** En España no se puede elegir el lote que vendes, así que el
  sistema debe saber la plusvalía exacta de cualquier venta parcial ANTES de proponerla.
- **Las posiciones no se guardan, se reconstruyen** reproduciendo las operaciones. Así no
  puede existir una posición que no cuadre con su historial.
- **El coste fiscal entra en la función objetivo, no en un informe aparte.** Una venta
  que cuesta 1.128 € de impuestos para ganar 651 € esperados no se propone. Que el
  sistema diga "no toques nada" es el resultado correcto, no un fallo.
- **Histéresis: se entra por el percentil 70 y se sale por el 50.** Sin ella una acción
  entra y sale cada trimestre por puro ruido, y cada vuelta cuesta impuestos.
- **Covarianza sobre 3 años, no sobre toda la historia.** Las correlaciones de hace veinte
  años no describen la cartera de hoy; usar todo lo disponible suena prudente y es lo
  contrario.
- **Sin `-ffast-math`.** Un backtest debe ser reproducible bit a bit.
- **La caché HTTP es obligatoria**, no un lujo: el sistema debe recalcular sin red.
- **`instrument.status`** guarda deslistadas y fusionadas: es lo que evitará el
  survivorship bias en el backtest de la fase 4.
- **Validación desde el día 1**: un dato malo no rompe el programa, produce un número
  plausible y equivocado. Las anomalías se registran en `data_issue`, no se ocultan.
- **Los múltiplos con denominador negativo son `n/d`, no negativos.** Un PER de -14 con
  pérdidas no significa "barato"; publicarlo envenena cualquier ranking.
- **Reverse DCF en vez de precio objetivo.** El DCF es tan sensible a `g` y `WACC` que dar
  "vale 142,37" finge una precisión inexistente. La pregunta útil es la inversa: qué
  crecimiento está descontando el precio de hoy, y si te lo crees.

## Fuentes de datos

Precios: **Yahoo Finance** (endpoint público, sin cuenta, con `adjclose` ajustado por splits
y dividendos; KO devuelve 14.298 sesiones desde 1970). Es un endpoint **no documentado**: sin
contrato de servicio y puede cortarse sin aviso. Se asume a conciencia y se mitiga con la
caché en disco —lo descargado sigue sirviendo— y con los adaptadores intercambiables.
**Tiingo** queda disponible como alternativa oficial si algún día hace falta (requiere token).

Fundamentales: **SEC EDGAR XBRL** (`data.sec.gov`), gratis y sin API key, con la fecha de
publicación de cada dato. AAPL da 8.104 hechos en 40 de los 41 conceptos, desde 2006.
La taxonomía US-GAAP es inconsistente —AAPL pasó de `SalesRevenueNet` a `Revenues` y de ahí
a `RevenueFromContractWithCustomerExcludingAssessedTax`— y por eso cada concepto tiene una
lista de tags ordenada por prioridad: la serie sale continua pese al cambio de tag.

Stooq se implementó primero por no requerir clave, pero añadió un reto anti-bot por
JavaScript: sortearlo no es una opción, así que el adaptador queda como referencia histórica.
Dos fuentes caídas y sustituidas sin tocar una línea del resto del sistema: la capa de
adaptadores se ha pagado sola antes de acabar la fase 0.

Las claves de API van en `$TIINGO_TOKEN` o `--token`. Nunca se escriben en la base de datos
ni en el log (las URLs con token se registran censuradas), y `config/secrets.ini` está en
`.gitignore`.
