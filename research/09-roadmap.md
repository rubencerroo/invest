# 09 — Roadmap

Principio rector: **cada fase debe terminar en algo que puedas usar de verdad.** Nada de
construir seis meses de infraestructura antes de ver un número útil.

---

## Fase 0 — Cimientos (1–2 semanas)
**Entregable: `invest.exe` que descarga datos de un ticker y los guarda.**

- [ ] Esqueleto CMake, C99, warnings a tope, MinGW-w64 o MSVC
- [ ] `core/`: arena, vec, date (día juliano + calendario de mercado), log, err
- [ ] SQLite integrado (amalgamación) + esquema v1 + sistema de migraciones
- [ ] libcurl + cJSON integrados; `http.c` con reintentos, backoff y caché en disco
- [ ] `invest fetch AAPL` → descarga precios y los guarda en la BD
- [ ] Framework de tests + CI local (script que compila, corre tests y ASan)

**Criterio de salida:** `invest fetch` funciona, los tests pasan, cero fugas en Valgrind/ASan.

---

## Fase 1 — Datos y métricas (3–4 semanas)
**Entregable: ficha completa de cualquier empresa del S&P 500, con todas las métricas.**

- [ ] Adaptador SEC EDGAR: `company_tickers.json`, `companyfacts`, `submissions`
- [ ] **Mapeador de conceptos XBRL** (el trabajo duro: sinónimos US-GAAP por campo)
- [ ] Adaptador de precios (Stooq bulk + Tiingo incremental)
- [ ] Adaptador BCE para tipos de cambio
- [ ] `normalize.c` → esquema canónico; `validate.c` → reglas de calidad
- [ ] `analytics/`: returns, stats, fundamentals, valuation (múltiplos + reverse DCF)
- [ ] `scores.c`: Piotroski, Altman Z, Beneish M, Magic Formula
- [ ] `invest score AAPL --explain` con salida completa en consola
- [ ] Informe HTML de ficha de empresa

**Criterio de salida:** los números de 10 empresas conocidas coinciden (±2%) con una fuente
externa de referencia. Este contraste manual es obligatorio, no opcional.

---

## Fase 2 — Screener y riesgo (3–4 semanas)
**Entregable: ranking del universo y análisis de riesgo de tu cartera real.**

- [ ] `universe.c`: carga del S&P 500 + filtros duros
- [ ] `factor.c`: normalización sectorial por percentil, sub-scores, score compuesto, vetos
- [ ] `risk.c`: σ, EWMA, beta, VaR/CVaR, drawdown, bootstrap por bloques
- [ ] `cov.c`: covarianza + **Ledoit-Wolf shrinkage**
- [ ] `portfolio/book.c` + `lots.c` (FIFO) + importador CSV del broker
- [ ] `perf.c`: TWR y TIR
- [ ] `invest screen --top 30` y `invest portfolio risk --report`
- [ ] Informe HTML: tabla de contribución al riesgo, heatmap de correlaciones, exposición por
      sector/país/divisa, número efectivo de posiciones

**Criterio de salida:** puedes responder "¿qué posición aporta más riesgo a mi cartera?" en
un comando. **Aquí el sistema ya te aporta valor real aunque pares el proyecto.**

---

## Fase 3 — Construcción de cartera (3–4 semanas)
**Entregable: propuestas de compra/venta razonadas.**

- [ ] `optimize.c`: 1/N, inverse-vol, risk parity (punto fijo), Markowitz con restricciones
- [ ] `cluster.c` + HRP
- [ ] `tax_es.c`: marginal, coste fiscal de venta, regla de 2 meses, ITF, dividendo neto
- [ ] `rules.c`: bandas de rebalanceo, histéresis, reglas de venta, prioridad al flujo nuevo
- [ ] `invest rebalance --cash 5000 --dry-run` con informe de decisión completo
- [ ] Comparativa lado a lado de los distintos métodos de pesos

**Criterio de salida:** el sistema propone órdenes concretas y explica el porqué de cada una,
incluyendo el coste fiscal estimado.

---

## Fase 4 — Backtesting (4–6 semanas) ⚠️ la fase más larga y la más importante
**Entregable: veredicto honesto sobre si la estrategia sirve.**

- [ ] Universo point-in-time con altas/bajas históricas y empresas deslistadas
- [ ] Indexación por `fecha_publicacion` + lag de seguridad en todas las consultas
- [ ] `backtest/engine.c`: bucle temporal, ejecución a apertura siguiente
- [ ] `costs.c`: comisiones, spread, FX, slippage, ITF, impuestos simulados
- [ ] `metrics.c`: todas las del doc 07 §5 + Deflated Sharpe + contador de configuraciones
- [ ] Walk-forward automatizado
- [ ] Suite de robustez: perturbación de parámetros, delay, bootstrap, cartera aleatoria de
      control, **test de fuga de futuro**
- [ ] Atribución factorial contra Fama-French (datos de K. French)
- [ ] Informe HTML de backtest con curva, drawdowns, tabla anual y por crisis

**Criterio de salida:** un backtest que aprueba los tests de robustez, o la conclusión
documentada de que la estrategia no bate al índice. **Ambos son resultados válidos del
proyecto.**

---

## Fase 5 — Operación diaria y pulido (continuo)
- [ ] `invest update` incremental + tarea programada de Windows
- [ ] Alertas: reglas de venta disparadas, deriva de pesos, resultados publicados, dividendos
- [ ] `invest tax-report --year` y generación de datos para modelo 720
- [ ] Europa: adaptador de fundamentales (o contratación de EODHD/Sharadar)
- [ ] Dashboard: informe HTML general de la cartera
- [ ] Backup automático de la BD y export a CSV

## Fase 6 — Opcional / ambición
- [ ] GUI (Dear ImGui o webview)
- [ ] Ranking cross-sectional con gradient boosting (con walk-forward estricto)
- [ ] Black-Litterman
- [ ] Monte Carlo de planificación: probabilidad de alcanzar objetivo patrimonial a N años
- [ ] Extracción asistida por LLM de riesgos declarados en los 10-K/informes anuales
- [ ] Multi-activo: bonos, oro, REITs → asignación estratégica completa

---

## Calendario realista

| Fase | Esfuerzo | Acumulado |
|---|---|---|
| 0 | 1–2 sem | 2 sem |
| 1 | 3–4 sem | 6 sem |
| 2 | 3–4 sem | 10 sem |
| 3 | 3–4 sem | 14 sem |
| 4 | 4–6 sem | 20 sem |

≈ **5 meses a ritmo de proyecto personal serio** (10–15 h/semana). La fase 1 (mapeo XBRL) y
la fase 4 (point-in-time) son las que más se subestiman: si algo se desvía, será ahí.

---

## Qué NO hacer

- ❌ Empezar por la GUI.
- ❌ Empezar por el backtest antes de que los datos sean fiables.
- ❌ Pagar un proveedor de datos antes de la fase 2.
- ❌ Invertir dinero real siguiendo el sistema antes de completar la fase 4.
- ❌ Añadir factores nuevos porque "mejoran el backtest". Cada factor nuevo debe tener
  justificación teórica **previa** y pasar el walk-forward.
