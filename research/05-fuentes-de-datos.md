# 05 — Fuentes de datos

La calidad del sistema está limitada por la calidad de los datos, no por el modelo.
Esta es la decisión más importante de todo el proyecto.

---

## 1. Qué necesitamos (recordatorio)

1. **Precios EOD ajustados** (splits + dividendos), ≥ 15 años, US + Europa.
2. **Fundamentales trimestrales y anuales**, ≥ 10 años, con **fecha de publicación**
   (no sólo fecha del periodo) → esto es lo que permite el backtest point-in-time.
3. **Composición histórica de índices** (para el universo sin survivorship bias).
4. **Tipos de cambio** EUR/USD, EUR/GBP, EUR/CHF diarios.
5. **Tipo libre de riesgo** (Bund/Letras a 3m, o T-bill para series en USD).
6. **Metadatos:** sector GICS, país, ISIN, estado del ticker.
7. Opcional: estimaciones de analistas, factores Fama-French.

---

## 2. Opciones gratuitas (fase 1 — con estas se puede construir todo el motor)

### 2.1 SEC EDGAR / `data.sec.gov` — ⭐ la mejor fuente gratuita de fundamentales US
- **Qué:** datos XBRL estructurados de todos los filings (10-K, 10-Q) de emisores US.
- **Coste:** gratis. **Sin API key.** Sólo exige una cabecera
  `User-Agent: Nombre contacto@email` identificable.
- **Endpoints clave:**
  - `https://www.sec.gov/files/company_tickers.json` → mapa ticker ↔ CIK
  - `https://data.sec.gov/api/xbrl/companyfacts/CIK##########.json` → **todos** los conceptos
    financieros históricos de una empresa en una llamada
  - `https://data.sec.gov/api/xbrl/frames/us-gaap/Revenues/USD/CY2025Q1I.json` → un concepto
    para todas las empresas en un periodo (ideal para cargas masivas)
  - `https://data.sec.gov/submissions/CIK##########.json` → histórico de filings con **fecha
    de aceptación** ← esto es el oro para point-in-time
- **Límite:** ~10 peticiones/segundo.
- **Pegas:** taxonomía US-GAAP inconsistente entre empresas (una usa `Revenues`, otra
  `RevenueFromContractWithCustomerExcludingAssessedTax`). Hay que escribir un **mapeador de
  conceptos** con una lista de sinónimos por campo. Es trabajo, pero se hace una vez y es la
  diferencia entre datos propios auditables y depender de un proveedor.
- **Cobertura:** sólo emisores US (incluye ADRs que presentan 20-F, con menos detalle).

### 2.2 Precios EOD gratuitos
| Fuente | Cobertura | Pegas |
|---|---|---|
| ~~**Stooq**~~ (`stooq.com/q/d/l/?s=aapl.us&i=d`) | US + Europa, CSV directo, sin key | ❌ **Descartada (verificado 2026-09-17):** sirve un reto anti-bot por JavaScript a los clientes que no son navegador. Sortearlo no es una opción. Además nunca dio precio ajustado por dividendos |
| ✅ **Yahoo Finance** (`query1.finance.yahoo.com/v8/finance/chart/...`) | Global, `adjclose` ajustado por splits y dividendos, **sin cuenta ni API key**, histórico profundísimo (KO: 14.298 sesiones desde 1970) | **No oficial**, sin términos que lo permitan explícitamente, puede romperse sin aviso. Dos trampas verificadas: `range=max` degrada a barras MENSUALES sin decirlo (hay que usar `period1`/`period2`), y los timestamps son la apertura en UTC, así que sin aplicar `meta.gmtoffset` la fecha de sesión se desplaza un día |
| **Tiingo** free | US EOD desde 1962, 250 llamadas/día | Requiere key; límite bajo para cargas masivas, bien para actualización diaria |
| **Alpha Vantage** free | Global, incluye indicadores | 25 peticiones/día en el plan gratuito actual — inservible para cargar 1.000 tickers |
| **Nasdaq Data Link** free | Datasets históricos variados | Los buenos datasets (Sharadar) son de pago |

**Estrategia adoptada (tras implementar y probar las tres):** **Yahoo como fuente primaria**,
por no requerir cuenta, y **Tiingo como alternativa** ya implementada para el día que Yahoo
falle. Ambas dan precio ajustado por dividendos, requisito innegociable.
Tiingo sigue siendo la opción con términos de uso explícitos: devuelve `adjClose`, su CSV se
parsea con el mismo lector que ya existe, y su límite de 250 llamadas/día obliga a cargar el
universo por lotes a lo largo de varios días — asumible para una carga histórica que se hace
una sola vez.
El coste de Yahoo es el riesgo de corte; se mitiga con la caché en disco obligatoria (lo ya
descargado sigue sirviendo sin red) y con el adaptador de Tiingo listo para activarse con
una opción de línea de comandos.

> Lección confirmada en la práctica: la sección §1.4 "dependencia de fuentes gratuitas
> frágiles" no era teórica. Stooq cayó durante la propia fase 0. Costó una tarde porque los
> adaptadores son intercambiables; sin esa capa habría costado una reescritura.

### 2.3 Europa
El punto débil de lo gratuito. No existe un EDGAR europeo equivalente.
- **ESEF / OAM nacionales:** desde 2021 los emisores del EEE publican cuentas anuales en
  XBRL inline (ESEF). Se pueden descargar de los registros nacionales (CNMV en España,
  Companies House / FCA NSM en UK, Bundesanzeiger en Alemania), pero **no hay API unificada**
  y sólo hay anual, no trimestral, y con pocos años de historia. Viable pero laborioso.
- **CNMV** (España) publica estados financieros semestrales de cotizadas en XBRL/XML.
- Realista: **para Europa, los fundamentales se compran.** Es donde el pago se justifica.

### 2.4 Complementos gratuitos
- **Kenneth French Data Library** (Dartmouth): series diarias/mensuales de los factores
  Fama-French 5 + momentum, por región. Gratis. Imprescindibles para la atribución factorial.
- **FRED** (St. Louis Fed): tipos de interés, inflación, T-bills. API gratuita con key.
- **BCE SDW**: tipos de cambio oficiales EUR diarios. Gratis, sin key.
  `https://data-api.ecb.europa.eu/service/data/EXR/D.USD.EUR.SP00.A?format=csvdata`
- **Composición de índices:** no hay fuente gratuita fiable con historia. Las páginas de
  Wikipedia del S&P 500 tienen una tabla de altas/bajas históricas que sirve como aproximación
  para el backtest (no perfecta, pero infinitamente mejor que usar los componentes actuales).

---

## 3. Opciones de pago (fase 2, cuando el motor funcione)

| Proveedor | Precio orientativo | Fuerte en | Débil en |
|---|---|---|---|
| **EODHD** | desde ~20–80 $/mes según plan | Cobertura global (60+ mercados), 30 años de EOD, fundamentales + precios en un solo sitio. Mejor relación calidad/precio para este proyecto | Calidad de fundamentales europeos desigual |
| **Financial Modeling Prep (FMP)** | ~60–100 $/mes | Fundamentales muy completos derivados de EDGAR, ratios ya calculados, 30+ años | Cobertura no-US más floja; ha cambiado de precios/límites con frecuencia |
| **Tiingo** | ~22 $/mes | Precios EOD de gran calidad, histórico profundo, empresa estable y honesta | Fundamentales limitados |
| **Alpha Vantage** | ~50 $/mes | Facilísimo de integrar, muchos indicadores, MCP para agentes | Cobertura fundamental menos profunda |
| **Finnhub** | free generoso / ~50+ $/mes | Buen free tier, estimaciones, ESG, noticias | Fundamentales históricos limitados en free |
| **Polygon.io** | desde ~30 $/mes | Datos de mercado US de calidad institucional | Orientado a intradía; overkill aquí |
| **Sharadar SF1** (vía Nasdaq Data Link) | ~50–150 $/mes | ⭐ **Point-in-time real** con `datekey`, 20 años, sin survivorship bias, incluye deslistadas | Sólo US |
| **SimFin** | gratis limitado / ~20 €/mes | Datos bulk descargables en CSV, pensado justo para este caso | Cobertura menor |

### Recomendación de compra
- Si el backtest serio importa (y debería): **Sharadar SF1** es la que resuelve el problema
  más difícil (point-in-time + deslistadas). Es la única de la lista diseñada explícitamente
  para no mentirte en el backtest.
- Si la cobertura europea importa más: **EODHD**.
- Empezar por **0 €** con EDGAR + Yahoo y validar el motor con el universo US. Es una decisión
  que se puede aplazar meses.

---

## 4. Legalidad y términos de uso

- Los datos de mercado casi siempre se licencian para **uso personal, no redistribución**.
  Como la app es para ti y no publica datos, es compatible. **No** incluir en el repositorio
  ni distribuir ficheros de datos descargados.
- Las claves API van en un fichero de configuración local (o variable de entorno),
  **nunca hardcodeadas ni en git**.
- Scraping de webs que lo prohíben en sus términos (incluido el endpoint no documentado de
  Yahoo): riesgo real de bloqueo y zona gris legal. Aceptable como *fallback* personal,
  inaceptable como cimiento del sistema. Diseñar la capa de datos con **adaptadores
  intercambiables** precisamente por esto.

---

## 5. Diseño de la capa de datos (consecuencia de todo lo anterior)

```
                 ┌──────────────┐
  EDGAR  ───────►│              │
  Stooq  ───────►│   Adapter    │──► normalizador ──► SQLite (esquema propio)
  Tiingo ───────►│  (interfaz   │         │
  EODHD  ───────►│   común)     │         └──► tabla data_quality (huecos, outliers, revisiones)
  CSV manual ───►└──────────────┘
```

Reglas:
1. **Un único esquema interno canónico.** Los proveedores se adaptan a él, no al revés.
   Cambiar de proveedor debe ser cambiar un módulo, no reescribir el sistema.
2. **Cachear todo en SQLite.** Nunca llamar a la API para algo que ya se descargó.
   El backtest debe poder correr offline.
3. **Guardar el dato crudo** (JSON original comprimido) además del normalizado, para poder
   re-parsear si descubres un bug en el mapeo sin volver a descargar.
4. **Registrar `fecha_publicacion` de cada dato fundamental.** Sin esto no hay backtest honesto.
5. **Validaciones automáticas al ingerir:**
   - Activo = Pasivo + Patrimonio (tolerancia 0,5%)
   - Saltos de precio > 30% en un día sin split registrado → bandera
   - Ventas o activos que cambian > 500% → bandera
   - Huecos en la serie de precios mayores que festivos conocidos → bandera
   - Valores duplicados o fuera de orden cronológico → error
6. **Reproducibilidad:** cada ejecución del motor guarda un hash del snapshot de datos usado.

---

## 6. Volumen estimado

1.100 tickers × 20 años × 252 días ≈ 5,5 M filas de precio. En SQLite con índice compuesto
`(ticker_id, fecha)` y columnas REAL: ~400 MB. Fundamentales: 1.100 × 80 trimestres × ~60
campos ≈ 5 M filas, ~300 MB. **Total < 1 GB.** Perfectamente manejable en local sin
base de datos servidor. Una consulta de la serie completa de un ticker debe tardar < 5 ms.
