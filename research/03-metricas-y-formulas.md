# 03 — Catálogo de métricas y fórmulas

Todo lo que el motor debe saber calcular. Cada métrica lleva: fórmula, datos de entrada,
interpretación y trampas. Notación: `P` precio, `N` acciones en circulación (diluidas),
`r_t` rentabilidad del periodo t, `252` sesiones/año.

---

## 1. Tamaño y estructura de capital

| Métrica | Fórmula | Notas |
|---|---|---|
| Market Cap | `P × N_diluidas` | Usar acciones **diluidas**, no básicas |
| Enterprise Value (EV) | `MarketCap + DeudaTotal + IntMinoritarios + AccPreferentes − Caja y equivalentes` | EV es lo que "cuesta" comprar el negocio entero. Mejor que MarketCap para comparar empresas con deuda distinta |
| Deuda Neta | `DeudaTotal − Caja` | Negativa = caja neta |
| Net Debt / EBITDA | `DeudaNeta / EBITDA` | > 3 es apalancamiento alto (salvo utilities/REITs) |
| Interest Coverage | `EBIT / GastoFinanciero` | < 3 = frágil. < 1,5 = peligro |
| Dilución anual | `(N_t / N_{t-4trim}) − 1` | Positivo = te están diluyendo |

**Trampa:** la deuda de arrendamientos (IFRS 16 / ASC 842) entra en el balance desde 2019.
Compara periodos pre/post con cuidado o el apalancamiento parecerá dispararse artificialmente.

---

## 2. Rentabilidad y márgenes

| Métrica | Fórmula |
|---|---|
| Margen bruto | `BeneficioBruto / Ventas` |
| Margen operativo | `EBIT / Ventas` |
| Margen neto | `BeneficioNeto / Ventas` |
| Margen FCF | `FCF / Ventas` |
| ROE | `BeneficioNeto / PatrimonioNetoMedio` |
| ROA | `BeneficioNeto / ActivoTotalMedio` |
| **ROIC** | `NOPAT / CapitalInvertido`, con `NOPAT = EBIT × (1 − tasa_impositiva_efectiva)` y `CapitalInvertido = PatrimonioNeto + DeudaTotal − Caja` (o: ActivoFijo + Circulante neto) |
| Gross Profitability (Novy-Marx) | `BeneficioBruto / ActivoTotal` |
| ROIC − WACC | spread de creación de valor | 

**ROE vs ROIC:** ROE se puede inflar con deuda y con recompras (reduce el patrimonio). **ROIC es
la métrica de calidad real.** Si ROE >> ROIC, mira el apalancamiento antes de entusiasmarte.

**Trampa ROIC:** empresas con mucho fondo de comercio de adquisiciones (goodwill) tienen ROIC
bajo con el goodwill y alto sin él. Calcula las dos (`ROIC` y `ROIC ex-goodwill`) y muéstralas.

---

## 3. Flujo de caja (lo que menos se manipula)

```
FCF            = CashFlowOperativo − CapEx
FCF conservador= CashFlowOperativo − CapEx − SBC   (stock-based compensation)
Owner Earnings = BeneficioNeto + Amortización + Δ no-cash − CapEx_mantenimiento
Cash Conversion= CashFlowOperativo / EBITDA        (sano: > 0,8)
Accruals       = (BeneficioNeto − CashFlowOperativo) / ActivoTotalMedio
```

**Accruals (Sloan, 1996):** cuanto más alto, peor la calidad del beneficio. Es una de las
señales negativas mejor documentadas y es gratis de calcular. **Incluir sí o sí.**

**SBC:** en tecnología US, restar la retribución en acciones del FCF cambia radicalmente la
valoración. Muchos data providers no lo hacen. Calcúlalo tú y ofrece ambas vistas.

---

## 4. Valoración (Value)

| Múltiplo | Fórmula | Cuándo usarlo |
|---|---|---|
| P/E | `P / BPA` | Universal pero inútil con beneficios negativos o cíclicos |
| P/E Shiller (CAPE) | `P / media(BPA_real, 10 años)` | Cíclicas, índices |
| EV/EBIT | `EV / EBIT` | ✅ El mejor múltiplo general: neutral a estructura de capital |
| EV/EBITDA | `EV / EBITDA` | Capital-intensivas; ignora la amortización (cuidado) |
| EV/Sales | `EV / Ventas` | Empresas sin beneficio todavía |
| P/B | `P / ValorContable` | Bancos y aseguradoras. Roto para tecnología |
| P/B ajustado | `P / (ValorContable + I+D capitalizada)` | Corrige el sesgo de intangibles |
| **FCF Yield** | `FCF / MarketCap` | ✅ Intuitivo: "qué caja genera por euro invertido" |
| **EV/FCF** o FCF yield sobre EV | `FCF / EV` | Versión neutral a deuda |
| Earnings Yield (Greenblatt) | `EBIT / EV` | La otra mitad de la Magic Formula |
| Shareholder Yield | `(Dividendos + Recompras netas + Amortización de deuda) / MarketCap` | Mejor que dividend yield solo |
| PEG | `(P/E) / crecimiento_BPA_%` | Popular pero frágil: el denominador es una estimación |

**Normalización obligatoria:** los múltiplos **sólo son comparables dentro del mismo sector**.
Un EV/EBIT de 8 es caro en un banco y barato en software. Por eso el score se calcula
**cross-sectional dentro del sector GICS** (doc 04).

### Valoración intrínseca (DCF) — módulo separado
```
EV = Σ_{t=1..n} FCF_t / (1+WACC)^t  +  [FCF_n × (1+g) / (WACC − g)] / (1+WACC)^n
Equity Value = EV − DeudaNeta ;  Valor por acción = Equity Value / N
WACC = (E/(D+E)) × Ke + (D/(D+E)) × Kd × (1 − t)
Ke (CAPM) = Rf + β × ERP   [+ prima de tamaño/país si aplica]
```
**Advertencia:** el DCF es extremadamente sensible a `g` y `WACC`. Un cambio de `g` de 2% a 3%
puede mover el valor un 25%. Úsalo **al revés**: en lugar de "¿cuánto vale?", pregunta
"¿qué crecimiento está descontando el precio actual?" (reverse DCF). Eso sí es informativo y
es lo que el sistema debe mostrar. Acompañar siempre de análisis de sensibilidad (matriz
`g` × `WACC`) y de un rango, nunca un número único.

---

## 5. Crecimiento

```
CAGR(x, n años) = (x_final / x_inicial)^(1/n) − 1
```
Calcular CAGR a 3, 5 y 10 años de: Ventas, EBIT, BPA, FCF, Dividendo, Valor contable.

**Consistencia del crecimiento** (más útil que la media): desviación típica de las tasas de
crecimiento anual, o el R² de una regresión log-lineal de las ventas contra el tiempo.
Crecimiento del 8% estable > crecimiento medio del 12% con años de −30%.

---

## 6. Scores compuestos clásicos (implementar en fase 1, son fórmulas cerradas)

### Piotroski F-Score (0–9) — solidez fundamental
1 punto por cada condición cierta:
1. ROA > 0
2. CFO > 0
3. ΔROA > 0 (año contra año)
4. CFO > BeneficioNeto (calidad del beneficio)
5. Δ Apalancamiento LP < 0
6. Δ Current ratio > 0
7. Sin emisión de nuevas acciones
8. Δ Margen bruto > 0
9. Δ Rotación de activos > 0

≥ 7 es fuerte, ≤ 3 es débil. Piotroski (2000) mostró que aplicado sobre acciones *value*
separa muy bien los aciertos de las value traps.

### Altman Z-Score — riesgo de quiebra (empresas manufactureras cotizadas)
```
Z = 1.2·X1 + 1.4·X2 + 3.3·X3 + 0.6·X4 + 1.0·X5
X1 = CapitalCirculante / ActivoTotal
X2 = BeneficiosRetenidos / ActivoTotal
X3 = EBIT / ActivoTotal
X4 = ValorMercadoEquity / PasivoTotal
X5 = Ventas / ActivoTotal
```
Z > 2,99 zona segura · 1,81–2,99 gris · < 1,81 riesgo alto.
**No aplicar a bancos, aseguradoras ni REITs.** Existe variante Z'' para no manufactureras.

### Beneish M-Score — probabilidad de manipulación contable
8 variables (DSRI, GMI, AQI, SGI, DEPI, SGAI, LVGI, TATA):
```
M = −4.84 + 0.920·DSRI + 0.528·GMI + 0.404·AQI + 0.892·SGI
    + 0.115·DEPI − 0.172·SGAI + 4.679·TATA − 0.327·LVGI
```
M > −1,78 → señal de alerta. (Detectó Enron.) Alta tasa de falsos positivos: úsalo como
bandera para revisión manual, **no como filtro automático de exclusión**.

### Magic Formula (Greenblatt)
`rank(EBIT/EV) + rank(ROIC)`, menor suma = mejor. Simple y sorprendentemente resistente.
Buen benchmark interno contra el que medir tu score multifactor.

---

## 7. Métricas de riesgo

### 7.1 Rentabilidades
```
Simple:      r_t = P_t / P_{t-1} − 1
Logarítmica: l_t = ln(P_t / P_{t-1})       ← usar para agregación temporal
Total return: incluir dividendos → usar precios ajustados
```
**Crítico:** usar siempre **precios ajustados por dividendos y splits**, o el momentum y la
volatilidad saldrán mal.

### 7.2 Volatilidad
```
σ_diaria  = sqrt( Σ(r_t − r̄)² / (n−1) )
σ_anual   = σ_diaria × sqrt(252)
```
Variantes útiles:
- **EWMA** (RiskMetrics, λ=0,94): `σ²_t = λ·σ²_{t-1} + (1−λ)·r²_{t-1}` — reacciona rápido.
- **GARCH(1,1)**: `σ²_t = ω + α·r²_{t-1} + β·σ²_{t-1}` — mejor para proyectar. Fase 2.
- **Downside deviation**: sólo con `r_t < objetivo`. Alimenta el Sortino.

### 7.3 Beta y CAPM
```
β = Cov(r_activo, r_mercado) / Var(r_mercado)
α_Jensen = r̄_activo − [Rf + β(r̄_mercado − Rf)]
```
Usar 3–5 años de datos semanales (menos ruido que diarios, más muestra que mensuales).
**Beta ajustada (Blume):** `β_aj = 0,67·β + 0,33·1,0` — las betas revierten a 1.

### 7.4 Ratios ajustados por riesgo
```
Sharpe   = (r̄_p − Rf) / σ_p
Sortino  = (r̄_p − Rf) / σ_downside
Calmar   = CAGR / |MaxDrawdown|
Treynor  = (r̄_p − Rf) / β_p
Information Ratio = (r̄_p − r̄_bench) / σ(r_p − r_bench)      ← el que importa para estrategia activa
```
**Aviso:** el Sharpe de una serie con pocas observaciones tiene un error estándar enorme
(≈ `sqrt((1+0,5·SR²)/n)`). Con 3 años de datos mensuales (n=36), un Sharpe de 0,8 no es
distinguible estadísticamente de 0,2. No tomar decisiones por diferencias pequeñas de Sharpe.

### 7.5 Drawdown
```
Peak_t = max(V_0..V_t)
DD_t   = V_t / Peak_t − 1
MaxDD  = min(DD_t)
```
Registrar también: duración del drawdown y **tiempo de recuperación**. Para un inversor a
10 años, el MaxDD y su duración predicen mucho mejor el abandono de la estrategia que la
volatilidad.

### 7.6 VaR y CVaR
```
VaR histórico (95%)  = percentil 5 de la distribución empírica de r
VaR paramétrico      = μ − 1,645·σ           (asume normalidad: subestima colas)
CVaR / Expected Shortfall = media de los r peores que el VaR   ← preferible
```
Para un horizonte largo, más útil que el VaR diario: **VaR anual con bootstrap por bloques**
(remuestrear bloques de 20–60 días para preservar la autocorrelación y los clusters de
volatilidad). Esto es fácil de implementar en C y da un rango realista de "peor año plausible".

### 7.7 Riesgo de cartera
```
σ_p² = wᵀ Σ w                                        (Σ = matriz de covarianzas)
MCR_i (marginal contribution to risk) = (Σw)_i / σ_p
CTR_i (contribution to risk)          = w_i × MCR_i ;   Σ CTR_i = σ_p
% riesgo de i                          = CTR_i / σ_p
```
**Esta es la tabla más valiosa de todo el informe.** Enseña que una posición del 6% puede
aportar el 20% del riesgo. Es la métrica que un particular nunca calcula y que cambia decisiones.

**Ratio de diversificación** (Choueifaty): `DR = (Σ w_i σ_i) / σ_p`. DR=1 → nula diversificación.

**Número efectivo de posiciones:** `1 / Σ w_i²` (inverso del índice Herfindahl). Si tienes
25 posiciones y ENP = 9, estás mucho menos diversificado de lo que crees.

### 7.8 Estimación de la matriz de covarianzas (el punto débil)
Con N activos necesitas N(N+1)/2 parámetros. Para N=30 son 465 con quizá 750 observaciones:
la matriz muestral es ruidosa y casi singular. Opciones, de menor a mayor esfuerzo:
1. **Ledoit–Wolf shrinkage:** `Σ_shrunk = δ·F + (1−δ)·S` (F = objetivo estructurado, p.ej.
   correlación media constante). δ óptimo tiene fórmula cerrada. **Es la opción recomendada:
   ~60 líneas de C y mejora mucho las carteras optimizadas.**
2. Modelo factorial (covarianza implícita por exposición a factores).
3. Denoising por RMT / Marchenko-Pastur (López de Prado).

---

## 8. Métricas de cartera y rendimiento

```
TWR (time-weighted)  = Π(1 + r_subperiodo) − 1     ← mide la ESTRATEGIA (comparable a índice)
MWR / TIR (money-weighted): resolver Σ CF_t/(1+IRR)^t = 0   ← mide TU resultado con aportaciones
```
Mostrar las dos. Difieren cuando hay aportaciones, y la diferencia entre ambas es literalmente
la medida de cuán bien o mal has cronometrado tus aportaciones.

**Atribución (Brinson-Fachler):** descomponer el exceso vs benchmark en efecto asignación
(sector) + efecto selección (acciones dentro del sector) + interacción. Fase 2–3.

**Atribución factorial:** regresión de los retornos de tu cartera sobre los factores
Fama–French + momentum (datos gratis en la web de Kenneth French). Te dice si tu "alfa" es
en realidad exposición a un factor conocido. Muy revelador y fácil.

---

## 9. Divisa

Para una cartera en EUR con activos en USD:
```
r_EUR = (1 + r_local) × (1 + r_FX) − 1
```
El riesgo divisa puede ser 8–10% de volatilidad anual, comparable al riesgo bursátil de una
acción concreta. **Hay que medirlo como una exposición de primer nivel**, no como un detalle.
Para largo plazo, la literatura (Campbell, Serfaty-de Medeiros & Viceira, 2010) sugiere que
en renta variable la cobertura sistemática de divisa no aporta claramente: el USD tiende a
actuar como refugio y cubrirlo puede aumentar el riesgo total. Medir siempre; cubrir, casi nunca.

---

## 10. Datos mínimos necesarios por empresa

Para calcular todo lo anterior, por ticker hace falta:

**Series de precio (diario, ajustado):** fecha, open, high, low, close, adj_close, volumen.
**Estados financieros trimestrales y anuales (≥10 años):**
- PyG: Ventas, Coste de ventas, Beneficio bruto, SG&A, I+D, EBIT, Gasto financiero,
  Impuestos, Beneficio neto, BPA básico y diluido
- Balance: Activo total, Circulante, Caja, Existencias, Clientes, Inmovilizado, Goodwill,
  Intangibles, Pasivo total, Pasivo circulante, Deuda CP, Deuda LP, Patrimonio neto, Minoritarios
- Flujos: CFO, CapEx, SBC, Depreciación/Amortización, Dividendos pagados, Recompras,
  Emisiones, CF inversión, CF financiación
- Acciones en circulación (básicas y diluidas), dividendo por acción
**Metadatos:** sector y subsector GICS, país, divisa, mercado, ISIN, fecha IPO, estado
(activa/deslistada/fusionada) ← **este último campo es el que evita el survivorship bias**.
