# 07 — Backtesting y validación: cómo no engañarte a ti mismo

> Un backtest es fácil de hacer bonito. La dificultad entera del proyecto está aquí.
> Si el doc 04 es el corazón, este es el sistema inmunitario.

---

## 1. La regla madre

**Un backtest no demuestra que una estrategia funciona. Sólo puede demostrar que NO funciona.**

Con 1.100 activos y 20 años de datos, si pruebas 200 variantes de parámetros, encontrarás por
puro azar varias con Sharpe > 1,5. Eso no es descubrimiento, es minería de ruido. El objetivo
del backtest en este proyecto es **descartar**, no confirmar.

---

## 2. Los siete sesgos que hay que matar

### 2.1 Survivorship bias
Backtestear con los componentes *actuales* del S&P 500 significa que sólo usas empresas que
sobrevivieron y triunfaron. Infla la rentabilidad típicamente **1–4 puntos anuales**.
**Solución:** universo point-in-time con altas/bajas fechadas e inclusión de empresas
quebradas, opadas y deslistadas, con su retorno final real (a menudo −100%).

### 2.2 Look-ahead bias
Usar en la fecha `t` un dato que en realidad se publicó en `t+45 días`. El caso clásico:
los resultados del Q4 de 2024 llevan fecha "2024-12-31" pero se publicaron en febrero de 2025.
**Solución:** cada dato fundamental se indexa por `fecha_publicacion`, y el motor sólo puede
consultar `WHERE fecha_publicacion <= fecha_simulacion`. Añadir además un **lag de seguridad
de 3–5 días naturales**. Es la razón #1 por la que un backtest casero parece genial.

**Subcaso venenoso: las restatements.** Si tu proveedor te da el dato *revisado* de 2015, estás
viendo una cifra que en 2015 nadie conocía. Sólo los datasets point-in-time reales
(Sharadar SF1, Compustat PIT) resuelven esto. Con EDGAR se resuelve leyendo el filing original
y no el posterior.

### 2.3 Data snooping / overfitting
Probar hasta que salga. **Soluciones:**
- Fijar los parámetros *a priori* por argumento teórico (doc 04, §3.4).
- Separar **in-sample** (p.ej. 2000–2014) y **out-of-sample** (2015–2025), y tocar el
  out-of-sample **una sola vez**, al final. Si lo miras y ajustas, ya no es out-of-sample.
- **Walk-forward** (ver §4).
- **Deflated Sharpe Ratio** (Bailey & López de Prado, 2014): corrige el Sharpe por el número
  de configuraciones probadas. Si has probado 50 variantes, el umbral de significancia sube
  muchísimo. Implementarlo y mostrarlo en cada informe de backtest, junto al número de pruebas
  realizadas (que el sistema debe contar automáticamente).

### 2.4 Costes ignorados
Un backtest sin costes es ficción. Modelar:
```
comision   = max(coste_fijo, pct × valor)        # p.ej. max(1€, 0,05%)
spread     = 0,5 × bid_ask_pct                    # 0,02% blue chip, 0,3%+ small cap
slippage   = f(tamaño_orden / volumen_medio)      # despreciable para un particular
FX         = 0,25% cada conversión de divisa      # ¡no olvidar!
impuestos  = simular FIFO y tributación real (doc 08)
custodia   = comisión anual del broker si la hay
```
Regla de sanidad: si la estrategia deja de ser atractiva al subir los costes un 50%, es que
vivía de los costes, no del modelo.

### 2.5 Sesgo de selección del periodo
2009–2021 fue un mercado alcista excepcional. Toda estrategia larga parece brillante ahí.
**Solución:** evaluar explícitamente por sub-periodos y en los regímenes malos:
2000–2002, 2007–2009, 2011, 2018 Q4, 2020 Q1, 2022. Una tabla de rendimiento por año y por
crisis dice más que un Sharpe global.

### 2.6 Sesgo de supervivencia del propio investigador
Si ya sabes que Apple subió mucho, tu "modelo" tenderá a incluir características de Apple.
Difícil de eliminar; se mitiga con parámetros fijados a priori y con validación en mercados
distintos (probar en Europa y Japón un modelo diseñado con datos US).

### 2.7 Liquidez y capacidad
Menos crítico para un particular, pero: si el modelo elige micro-caps donde tu orden sería el
20% del volumen diario, el backtest es irreal. El filtro de volumen (doc 04, §2) lo resuelve.

---

## 3. Arquitectura del motor de backtest

```
para cada fecha_rebalanceo en calendario:
    1. universo_t  = componentes del índice EN esa fecha (activos y deslistados incluidos)
    2. datos_t     = SELECT ... WHERE fecha_publicacion <= fecha_rebalanceo − lag
    3. precios_t   = precios hasta fecha_rebalanceo (nunca posteriores)
    4. score_t     = calcular con SOLO datos_t
    5. objetivo_t  = optimizador(score_t, cov estimada con datos hasta t)
    6. órdenes_t   = aplicar bandas, mínimos, costes fiscales
    7. ejecutar al precio de APERTURA del día siguiente (nunca al cierre de hoy)
    8. actualizar libro: posiciones, lotes FIFO, caja, dividendos, impuestos
entre rebalanceos:
    aplicar retornos diarios, dividendos, splits, deslistamientos (con su retorno terminal)
```

**Detalles que importan más de lo que parece:**
- Ejecutar a la apertura siguiente (o al VWAP del día siguiente), nunca al cierre de la fecha
  de señal. Un backtest que compra al cierre del día que calcula la señal se roba ~1% anual.
- Tratar los deslistamientos correctamente: si una empresa quiebra, la posición vale 0, no
  "desaparece de la muestra".
- Dividendos: reinvertir explícitamente o acumular en caja, pero **modelar la retención fiscal
  en origen** (15% US con W-8BEN, 26% Francia, etc. — doc 08).
- La caja no es gratis ni infinita: modelar el interés (o su ausencia) y no permitir números
  rojos.

---

## 4. Protocolos de validación

### 4.1 Walk-forward
```
Entrena 2000-2007 → valida 2008-2009
Entrena 2000-2009 → valida 2010-2011
Entrena 2000-2011 → valida 2012-2013
...
```
Concatenar todos los tramos de validación da una curva out-of-sample honesta. Es el protocolo
estándar y el que debe usarse si en algún momento se ajusta algún parámetro.

### 4.2 Combinatorial Purged Cross-Validation (López de Prado)
Para series financieras, el k-fold clásico filtra información porque las observaciones se
solapan. CPCV usa **purging** (eliminar observaciones cercanas al límite del fold) y
**embargo** (descartar un margen después). Fase 3, pero conviene conocerlo.

### 4.3 Tests de robustez obligatorios
| Test | Qué se espera de una estrategia real |
|---|---|
| Perturbar cada parámetro ±20% | El rendimiento cambia poco y de forma continua |
| Retrasar todas las señales 1 mes | Degrada algo, no se desploma |
| Quitar el mejor año | Sigue siendo positiva |
| Quitar el top 5% de contribuidores | No se hunde (si sí, era suerte concentrada) |
| Aleatorizar el orden de los bloques (bootstrap) | El Sharpe real está en el centro de la distribución simulada |
| Correr en otro mercado (Europa si se diseñó en US) | Dirección coherente |
| **Estrategia aleatoria de control** | Generar 1.000 carteras aleatorias con las mismas restricciones. Tu estrategia debe estar claramente fuera de esa distribución, no en el percentil 70 |

Ese último test es el más barato y el más brutal. Muchísimos sistemas "ganadores" no baten a
una cartera aleatoria del mismo universo con las mismas restricciones de peso.

### 4.4 Benchmarks contra los que medir siempre
1. **MSCI World / S&P 500 total return en EUR** (el benchmark real, el que puedes comprar).
2. Equal-weight del universo filtrado (¿el alfa viene del score o sólo de los filtros?).
3. Magic Formula simple (¿el modelo complejo bate al simple?).
4. La misma estrategia con score aleatorio (¿el alfa viene de la señal o de la construcción?).

Descomponer así es lo que te dice **de dónde** viene el resultado. Sin esto no aprendes nada.

---

## 5. Métricas del informe de backtest

```
CAGR, CAGR excedente vs benchmark
Volatilidad anualizada, Sharpe, Sortino, Calmar
Information Ratio y Tracking Error vs benchmark
Max Drawdown, duración y tiempo de recuperación
Rentabilidad año a año, y en cada crisis
% de meses positivos, mejor/peor mes
Turnover anual, coste total pagado (comisiones + spread + FX + impuestos)
Nº efectivo de posiciones, concentración máxima alcanzada
Exposición factorial media (regresión sobre Fama-French + MOM)  ← ¿es alfa o es beta a un factor?
Deflated Sharpe Ratio y nº de configuraciones probadas
```

---

## 5 bis. Lo que salió al implementarlo (2026-09-18)

Primer backtest real del sistema, universo de 48 empresas US, 2019-2026, top 10,
rebalanceo trimestral, con costes e impuestos:

| | Estrategia | Índice (SPY) |
|---|---|---|
| CAGR | 9,25% | **15,64%** |
| Volatilidad | 17,37% | 19,37% |
| Sharpe | 0,42 | **0,70** |
| Máximo drawdown | −28,5% | −34,1% |
| Information ratio | **−0,59** | — |

**Fricción total: 40,4% del capital inicial en 7,7 años**, de la cual 31.644 € de
impuestos y 8.755 € de comisiones y spread. Rotación anual: 239%.

Tres lecciones, por orden de importancia:

1. **La rotación es el problema, no el modelo.** Con una rotación del 239% anual, la
   estrategia necesitaría batir al índice por más de 5 puntos brutos sólo para
   empatar después de impuestos. El score puede ser bueno o malo; a esa rotación da
   igual. Antes de tocar los factores hay que bajar la rotación.

2. **Las bandas ayudan poco si la selección churnea.** Añadir bandas de rebalanceo
   (2 p.p. y 25%) bajó la rotación del 260% al 239%: casi nada. El motivo es que el
   top-10 de 43 candidatos cambia mucho cada trimestre, y eso fuerza posiciones
   enteras, no ajustes. La histéresis del doc 04 §4 hay que aplicarla a la
   SELECCIÓN, no sólo a los pesos.

3. **Menor volatilidad y menor drawdown no compensan 6 puntos de CAGR.** La cartera
   es más tranquila que el índice, pero el Sharpe es peor. Es el recordatorio de que
   "menos riesgo" sólo vale si la rentabilidad ajustada mejora.

### Lo que dijo la batería de robustez

| Prueba | CAGR | vs base | Lectura |
|---|---|---|---|
| referencia (2021-2026) | 7,16% | — | |
| costes ×1,5 | 7,01% | −0,15 p | estable: no vivía de los costes |
| **señal retrasada 1 mes** | **9,28%** | **+2,12 p** | ⚠ retrasarla MEJORA |
| **rebalanceo anual** | **10,95%** | **+3,79 p** | ⚠ tocar menos es mejor |
| top 10 en vez de 15 | 7,16% | 0,00 p | insensible |
| peso máximo 5% | 7,16% | 0,00 p | insensible |
| control: señal aleatoria | 5,80% | −1,36 p | la señal aporta, pero poco |

Las dos filas marcadas son el diagnóstico completo del problema:

- **Retrasar la señal un mes mejora el resultado.** No es una fuga de futuro —una fuga
  haría que la versión sin retraso saliera artificialmente *bien*, no al revés—. Es que
  la frescura de la señal no aporta nada y el trasiego que provoca cuesta dinero.
- **Rebalancear una vez al año en vez de cuatro gana 3,8 puntos.** Misma señal, mismo
  universo, mismas restricciones: sólo tocar menos.
- **El control aleatorio queda 1,36 puntos por debajo.** Hay señal, pero es débil, y se
  la come la fricción con facilidad.

### La corrección que salió de ahí

El doc 04 §4 prescribía histéresis **en la selección** (mantener una posición mientras
siga siendo razonable, en vez de venderla en cuanto sale del top N) y el motor no la
aplicaba: seleccionaba el top N a pelo y liquidaba el resto. Al implementarla:

| | Sin histéresis | Con histéresis |
|---|---|---|
| CAGR | 9,25% | **12,14%** |
| Rotación anual | 239% | **88%** |
| Fricción / capital inicial | 40,4% | **30,8%** |
| Sharpe | 0,42 | **0,62** |
| Exceso vs índice | −6,29 p | **−3,38 p** |
| Information ratio | −0,59 | −0,29 |

Casi tres puntos anuales que no vienen de mejorar el modelo, sino de **dejar de
rotar**. Sigue sin batir al índice, pero la mitad del agujero era fricción evitable.

Y una limitación que no se arregla con código: el universo son empresas que **hoy**
siguen cotizando. Ese survivorship bias infla el resultado entre 1 y 4 puntos
anuales, así que la diferencia real contra el índice es probablemente **peor** que
esos 3,4 puntos.

## 6. Cuándo dejar de hacer backtests

Cuando el resultado del walk-forward sea **estable y modesto**. Si tu backtest da 25% anual,
no has encontrado una mina: has encontrado un bug. Un sistema multifactor bien construido,
con costes e impuestos reales, aspira razonablemente a **1–3 puntos anuales sobre el índice,
con tracking error del 4–6% y con años malos**. Cualquier cosa por encima merece desconfianza
hasta que la expliques de forma convincente.

Y hay un desenlace que hay que aceptar de antemano como legítimo: **que el backtest honesto
diga que la estrategia no bate al índice**. En ese caso el proyecto no ha fracasado — te habrá
ahorrado años de rotación, comisiones e impuestos, y aún te queda un sistema de gestión y
control de riesgo de tu cartera, que sigue teniendo todo el valor.
