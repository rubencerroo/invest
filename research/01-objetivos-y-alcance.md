# 01 — Objetivos y alcance

## 1. El problema real

Un inversor particular a largo plazo tiene tres problemas que el software puede resolver bien:

| Problema | Síntoma típico | Qué puede hacer el software |
|---|---|---|
| **Selección** | "Tengo 40 empresas en el radar y no sé comparar" | Puntuación homogénea y reproducible sobre el mismo conjunto de métricas |
| **Construcción** | "Tengo 12 posiciones pero el 60% es tecnología US en USD" | Detección de concentración real (sector, país, divisa, factor) y pesos con restricciones |
| **Disciplina** | "Vendí en marzo porque bajaba" | Reglas de venta/rebalanceo escritas *antes*, y alertas cuando se disparan |

Y uno que **no** puede resolver: predecir el precio. Cualquier diseño que dependa de acertar
la dirección a 12 meses está mal planteado para este caso de uso.

## 2. Objetivos del sistema

**O1. Universo y cribado.** Mantener una base local de N empresas (objetivo inicial: S&P 500
+ STOXX 600 + IBEX 35 ≈ 1.100 tickers) con precios EOD e histórico fundamental, y aplicar
filtros duros configurables.

**O2. Puntuación multifactor.** Para cada acción del universo, un score 0–100 compuesto por
sub-scores de Value, Quality, Momentum, Low-Vol, Growth y (opcional) Dividend, todos
normalizados *cross-sectional* dentro del sector.

**O3. Riesgo.** Para cada acción y para la cartera: volatilidad, beta, correlación,
max drawdown, VaR/CVaR, contribución al riesgo de cada posición, exposición por sector /
país / divisa / factor.

**O4. Construcción de cartera.** Dado el score, el riesgo y un conjunto de restricciones
(máx. 8% por posición, máx. 25% por sector, mín. 15 posiciones, etc.), proponer pesos objetivo
y la **lista de órdenes** (comprar X, vender Y, ajustar Z) para pasar de la cartera actual a
la objetivo, minimizando rotación y coste fiscal.

**O5. Reglas de venta.** Evaluar continuamente las condiciones de salida definidas: deterioro
de tesis (calidad/score cae por debajo de umbral), sobrevaloración extrema, peso excesivo por
revalorización, o cambio estructural.

**O6. Seguimiento y contabilidad.** Cartera real con operaciones, dividendos, comisiones,
retenciones, coste medio y FIFO, TWR y MWR (TIR), y P&L realizado/no realizado.

**O7. Backtesting.** Poder responder "¿qué habría hecho esta estrategia 2005–2025?" sin
mentirme (ver doc 07).

**O8. Informes.** Salida legible: HTML autocontenido + CSV, no sólo números en consola.

## 3. Fuera de alcance (explícito)

- ❌ Ejecución de órdenes / conexión a broker para operar. El sistema **propone**, tú ejecutas.
- ❌ Datos intradía, tick data, order book, day trading, apalancamiento, opciones.
- ❌ Predicción de precios, señales "compra ya", modelos de series temporales tipo LSTM
  sobre el precio (evidencia pobre, sobreajuste garantizado).
- ❌ Asesoramiento personalizado: el sistema no conoce tu situación fiscal completa,
  tu horizonte real ni tu tolerancia psicológica al riesgo. Los parámetros los pones tú.
- ❌ Criptomonedas (posible fase futura, pero cambia el modelo de riesgo por completo).

## 4. Perfil asumido (parametrizable)

Todo esto son **valores por defecto del fichero de configuración**, no supuestos fijos:

```ini
[perfil]
horizonte_anios      = 10
aportacion_mensual   = 0            ; DCA opcional
rebalanceo           = trimestral   ; o por bandas (drift > 25% relativo)
divisa_base          = EUR
max_peso_posicion    = 0.08
min_posiciones       = 15
max_posiciones       = 30
max_peso_sector      = 0.25
vol_objetivo_anual   = 0.15         ; opcional, para sizing
```

## 5. Criterios de éxito del proyecto

El sistema es un éxito si, al cabo de un año de uso:

1. Puedo responder en < 1 minuto: "¿cuál es mi exposición real a tipos de interés / a USD /
   al factor momentum?" — hoy no puedo.
2. Cada compra y cada venta tiene un motivo registrado y una regla asociada, no una corazonada.
3. El backtest walk-forward de la estrategia no es peor que "comprar un MSCI World y no tocarlo"
   **ajustado por riesgo y después de costes e impuestos**. Si lo es, el sistema me habrá
   ahorrado dinero diciéndomelo.

> Punto 3 es el más importante y el más incómodo: el benchmark honesto de todo esto es un
> índice global barato. El sistema debe medirse contra él siempre, y hay que estar dispuesto
> a aceptar la respuesta.
