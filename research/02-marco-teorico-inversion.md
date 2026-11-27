# 02 — Marco teórico: qué sabemos que funciona a largo plazo

## 1. Punto de partida incómodo: la hipótesis de mercado eficiente (EMH)

Fama (1970). En forma **semi-fuerte**, dice que el precio ya incorpora toda la información
pública: análisis fundamental sobre datos públicos no debería dar exceso de rentabilidad.

La evidencia real es intermedia: el mercado es **muy** eficiente pero no perfectamente.
Los desvíos persistentes que han sobrevivido al escrutinio son pocos, y la explicación
mayoritaria es que **no son "gratis"**: o son compensación por un riesgo real, o vienen de
sesgos de comportamiento que duran porque son psicológicamente difíciles de explotar
(hay que comprar lo que da asco durante años).

Consecuencia de diseño: **el sistema no busca ineficiencias exóticas, busca exposición
sistemática y barata a primas de riesgo conocidas, bien diversificada y sin pagar de más.**

## 2. Los factores con más evidencia

### 2.1 Value (valoración)
- **Origen:** Graham & Dodd (1934); formalizado en Fama–French (1992, 1993) como HML
  (High Minus Low book-to-market).
- **Idea:** empresas baratas respecto a sus fundamentales rinden más que las caras.
- **Estado 2026:** es el factor que peor década ha tenido (≈2010–2020 fue nefasto; recuperación
  parcial 2021-2022). El debate central es si el **book value** está roto como métrica porque
  no captura intangibles (I+D, marca, software capitalizable). La respuesta práctica del sector:
  **usar value multi-métrica** (EV/EBIT, FCF yield, EV/Sales, shareholder yield) y ajustar
  book value por intangibles, en vez de P/B puro.
- **Riesgo:** value trap — barato porque el negocio se muere. Por eso nunca se usa solo.

### 2.2 Quality (calidad)
- **Origen:** Novy-Marx (2013, gross profitability); Asness, Frazzini & Pedersen,
  "Quality Minus Junk" (2019); Fama–French 5 factores (RMW, rentabilidad).
- **Idea:** empresas rentables, estables, poco endeudadas y que no diluyen al accionista
  rinden más de lo que su riesgo justifica.
- **Por qué importa aquí:** es el mejor **complemento** de value. Value + Quality ≈ lo que
  Greenblatt popularizó como "Magic Formula" (ROIC alto + EV/EBIT bajo) y lo que hace Buffett
  en la práctica (el paper de AQR "Buffett's Alpha", 2018: su rendimiento se explica
  en gran parte por quality + low-beta + apalancamiento barato del float).
- **Robustez:** alta. Es el factor que menos discusión genera.

### 2.3 Momentum (12-1)
- **Origen:** Jegadeesh & Titman (1993); Carhart (1997) lo añade como cuarto factor.
- **Idea:** lo que ha subido en los últimos 12 meses (excluyendo el último mes, que revierte)
  tiende a seguir subiendo 3–12 meses.
- **Robustez:** es el factor más persistente *out-of-sample* y en más mercados/activos
  (Asness, Moskowitz & Pedersen, "Value and Momentum Everywhere", 2013).
- **Problema:** **momentum crashes** (Daniel & Moskowitz, 2016). En giros bruscos de mercado
  (2009, marzo 2020) pierde brutalmente en semanas. Y tiene alta rotación → costes e impuestos.
- **Uso en este sistema:** como desempate y filtro de timing, con peso moderado,
  no como motor principal. Correlaciona negativamente con value, lo que es su mayor virtud.

### 2.4 Low volatility / Low beta (la "anomalía")
- **Origen:** Black, Jensen & Scholes (1972); Frazzini & Pedersen, "Betting Against Beta" (2014).
- **Idea:** contra lo que dice el CAPM, las acciones de **menor** beta han dado mejor
  rentabilidad ajustada a riesgo que las de beta alta.
- **Explicación:** restricciones de apalancamiento (quien no puede apalancarse compra beta alta
  para subir su rentabilidad esperada, y la encarece) + preferencia por "lotería".
- **Uso aquí:** muy relevante para cartera de largo plazo — reduce drawdowns, que es lo que
  realmente hace que la gente abandone la estrategia.

### 2.5 Size (tamaño)
- **Origen:** Banz (1981), SMB en Fama–French.
- **Estado:** el más debilitado. Gran parte desaparece al controlar por calidad
  (las small caps buenas sí rinden; las small caps "junk" destruyen el factor — ver
  AQR "Size Matters, If You Control Your Junk", 2018).
- **Uso aquí:** no como factor de score, sino como **eje de diversificación y de límite**
  (evitar micro-caps ilíquidas mediante filtro duro de capitalización y volumen).

### 2.6 Investment / Asset growth
- Empresas que crecen mucho su activo o que emiten muchas acciones rinden peor (CMA en
  Fama–French 5). Métrica barata de calcular y útil como penalización.
  Ojo: es básicamente "no compres empresas que diluyen".

### 2.7 Lo que NO usaremos como núcleo
- **Análisis técnico puro** (RSI, MACD, cruces de medias) para decidir *qué* comprar a 10 años:
  no hay evidencia sólida. Sí es admisible una media móvil de 200 sesiones como filtro de
  régimen a nivel índice (Faber, 2007) — reduce drawdown, pero también rentabilidad, y genera
  coste fiscal. Lo dejamos como módulo opcional desactivado por defecto.
- **Sentimiento de noticias / NLP sobre titulares:** señal muy corta (horas-días). No encaja.
- **Predicción de precio con ML (LSTM, etc.):** tasa de fracaso casi total fuera de muestra.
  ML sí tiene sitio, pero en otro papel — ver §4.

## 3. Cómo se combinan: la clave es la diversificación entre factores

Los factores **no** funcionan a la vez. Value pasó una década perdiendo mientras momentum y
quality ganaban. Un sistema que apueste todo a uno pasará 5–10 años dudando de sí mismo, y
eso es exactamente cuando la gente abandona.

Dos formas de combinar:

| Enfoque | Cómo | Resultado |
|---|---|---|
| **Portfolio blending / mixing** | Una cartera value + una cartera momentum + … y se suman | Diversifica, pero las posiciones se cancelan entre sí |
| **Signal blending / integrado** ✅ | Un único score por acción que ya combina los factores, y se selecciona por ese score | Mejor ratio de información; evita comprar y vender lo mismo en dos sublibros |

La evidencia (Fitzgibbons et al., AQR 2017; Bender & Wang 2016) favorece el **integrado**:
buscas la acción que es *razonablemente buena en varias dimensiones*, no la extrema en una.
Eso es lo que implementaremos (doc 04).

Regla práctica derivada: **ninguna acción entra sólo por ser la más barata**. Debe superar un
umbral mínimo en calidad y no estar en el decil peor de momentum.

## 4. Dónde sí encaja el machine learning

No para predecir el precio. Sí para:

1. **Ranking cross-sectional** (Gu, Kelly & Xiu, "Empirical Asset Pricing via Machine Learning",
   RFS 2020): gradient boosting / random forest sobre ~100 características fundamentales para
   predecir el *rendimiento relativo* a 12 meses. Funciona mejor que la regresión lineal, pero
   necesita datos point-in-time impecables y un walk-forward estricto. **Fase 3+, no fase 1.**
2. **Detección de anomalías contables**: M-Score de Beneish, F-Score de Piotroski, Z-Score de
   Altman. Son fórmulas cerradas, no ML, y son baratísimas de implementar. **Fase 1.**
3. **Clustering de correlaciones** para diversificación (HRP, doc 04) — esto es ML no
   supervisado y sí tiene valor real e inmediato.
4. **Extracción de datos** de informes/filings (un LLM leyendo un 10-K y sacando riesgos
   declarados o cambios de política contable). Útil como asistencia cualitativa, nunca como
   señal numérica automática.

## 5. El elefante en la habitación: costes, impuestos y el benchmark

Cualquier estrategia activa tiene que superar al índice **después** de:
- comisiones de compraventa (0,5–3 € por operación en un broker razonable, o 0,05–0,2% en otros)
- spread bid-ask (para blue chips, despreciable; para small caps, no)
- cambio de divisa (0,25–0,5% típico si tu broker cobra spread FX — esto es enorme y se olvida)
- **impuestos**: en España cada venta con ganancia tributa (19–30%, ver doc 08). Una estrategia
  con 100% de rotación anual arrastra una pérdida fiscal estructural frente a un buy-and-hold.

**Implicación de diseño clave:** el sistema debe penalizar la rotación explícitamente en la
función objetivo de construcción de cartera, no sólo "elegir las mejores acciones". Una mejora
de score del 3% no justifica pagar un 21% sobre la plusvalía latente que realizas al vender.

## 6. Referencias principales

- Fama, E. & French, K. (1993, 2015) — *Common risk factors*; *A five-factor asset pricing model*
- Jegadeesh, N. & Titman, S. (1993) — *Returns to Buying Winners and Selling Losers*
- Carhart, M. (1997) — *On Persistence in Mutual Fund Performance*
- Novy-Marx, R. (2013) — *The Other Side of Value: The Gross Profitability Premium*
- Asness, Frazzini & Pedersen (2019) — *Quality Minus Junk*
- Frazzini & Pedersen (2014) — *Betting Against Beta*
- Asness, Moskowitz & Pedersen (2013) — *Value and Momentum Everywhere*
- Daniel & Moskowitz (2016) — *Momentum Crashes*
- Gu, Kelly & Xiu (2020) — *Empirical Asset Pricing via Machine Learning*
- Piotroski, J. (2000) — *Value Investing: The Use of Historical Financial Statement Information*
- Beneish, M. (1999) — *The Detection of Earnings Manipulation*
- López de Prado, M. (2016, 2018) — *Building Diversified Portfolios that Outperform Out of Sample*; *Advances in Financial Machine Learning*
