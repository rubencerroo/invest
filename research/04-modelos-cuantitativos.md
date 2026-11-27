# 04 — Modelos cuantitativos: del universo a la lista de órdenes

Este es el corazón del sistema. Pipeline en 6 etapas.

```
[1] UNIVERSO  →  [2] FILTROS DUROS  →  [3] SCORE MULTIFACTOR  →
[4] SELECCIÓN  →  [5] PESOS (optimización)  →  [6] ÓRDENES (con fricción)
```

---

## 1. Universo

Fase 1: S&P 500 + STOXX Europe 600 + IBEX 35 (≈1.100 tickers, solapamiento aparte).
Fase 2: añadir Russell 2000 filtrado y Japón/Canadá.

**Requisito no negociable:** el universo debe ser **histórico y point-in-time**. Guardar
las altas y bajas de cada índice con fecha. Si backtesteas con los componentes *actuales*
del S&P 500, tu backtest está roto (ver doc 07, §2).

---

## 2. Filtros duros (binarios, antes de puntuar)

Se descarta la acción si falla cualquiera:

```
market_cap            >= 1.000 M€ (config)
volumen_medio_60d_EUR >= 2 M€/día        # que puedas entrar y salir
años_de_historico     >= 5               # necesitas serie para calcular tendencias
precio                >  1€              # evita penny stocks
NOT es_shell / SPAC / holding_sin_operativa
Altman_Z              >  1,81   (excepto bancos/seguros/REITs, que usan otro test)
interest_coverage     >  1,5
CFO_ultimos_3_años    >  0 en al menos 2 de 3
NOT en lista_exclusion_personal          # sectores/empresas que no quieres, por el motivo que sea
NOT auditor_con_salvedades / retraso en presentación de cuentas
```

Sectores con contabilidad estructuralmente distinta —**bancos, aseguradoras, REITs,
utilities reguladas**— deben ir por una **rama de métricas propia** (P/TBV, ratio CET1,
combined ratio, FFO/AFFO, RAB) o quedar excluidos en fase 1. Meterlos en el mismo score que
una industrial produce basura silenciosa. **Recomendación fase 1: excluirlos** y añadirlos
después con su propio modelo.

---

## 3. Score multifactor

### 3.1 Normalización (lo que hace que todo sea comparable)

Para cada métrica bruta `x`, dentro de cada **sector GICS** y en cada **fecha**:

```
1. Winsorizar al percentil [1, 99]          # mata outliers, no los elimina
2. z-score:  z = (x − mediana_sector) / MAD_sector × 1,4826
   (mediana + MAD en vez de media + σ: robusto a colas)
3. Clip a [−3, +3]
4. Si la métrica es "menor es mejor" (EV/EBIT), invertir el signo
```

Alternativa más robusta aún y trivial en C: **rank percentil** dentro del sector →
`p ∈ [0,1]` → convertir a z con la inversa de la normal. Pierde información de magnitud pero
es inmune a distribuciones raras. **Recomendación: percentil para fase 1.**

### 3.2 Sub-scores

Cada sub-score es la media de los z-scores de sus componentes (ignorando NaN, con un mínimo
de componentes disponibles, p.ej. 3 de 5, o la métrica se marca como no evaluable).

| Sub-score | Componentes | Peso por defecto |
|---|---|---|
| **VALUE** | EV/EBIT ⁻¹, FCF/EV, Earnings yield, EV/Sales ⁻¹, P/B ajustado ⁻¹, Shareholder yield | 0,25 |
| **QUALITY** | ROIC, Gross profitability, Margen FCF, estabilidad de márgenes (σ⁻¹), F-Score, Accruals ⁻¹, Net debt/EBITDA ⁻¹ | 0,30 |
| **MOMENTUM** | Retorno 12-1m, retorno 6-1m, % sobre máximo 52s, revisiones de estimaciones (si hay datos) | 0,15 |
| **LOW-VOL** | σ 12m ⁻¹, beta ⁻¹, MaxDD 3a ⁻¹ | 0,15 |
| **GROWTH** | CAGR ventas 5a, CAGR FCF 5a, consistencia (R²), reinversión a ROIC alto | 0,15 |

`SCORE = Σ w_i × subscore_i`, luego se re-escala a 0–100 por percentil para que sea legible.

### 3.3 Reglas de veto (sobre el score compuesto)
Un score alto no basta. Se aplican **condiciones de guarda** que descalifican aunque puntúe bien:
```
quality_percentil < 0,30   → descartar (evita value traps)
momentum_percentil < 0,10  → aplazar compra 1 trimestre (no comprar cuchillos cayendo)
M-Score > −1,78            → marcar en rojo, requiere revisión manual antes de comprar
dilución_anual > 3%        → penalización fuerte
```

### 3.4 Elección de pesos: NO los optimices
La tentación es ajustar `w` para maximizar el backtest. **Eso es sobreajuste puro** y es la
forma número 1 en la que estos sistemas fallan en real. Opciones legítimas:
- Pesos iguales entre sub-scores (sorprendentemente difícil de batir).
- Pesos por convicción teórica, fijados *a priori* (la tabla de arriba).
- Pesos inversamente proporcionales a la volatilidad histórica de cada prima factorial.

Y luego **comprobar la sensibilidad**: si mover un peso de 0,25 a 0,20 cambia el resultado
del backtest drásticamente, el resultado no era real.

---

## 4. Selección

De las acciones que pasan filtros, ordenadas por score:
- Tomar candidatos del top decil, aplicando **restricción de sector antes de seleccionar**
  (no más de K por sector), para que la cartera no salga toda de la misma industria barata.
- Aplicar una **banda de histéresis**: una acción en cartera no se vende hasta que cae por
  debajo del percentil 50 (no del 70 con el que entró). Reduce la rotación enormemente con
  pérdida mínima de calidad de señal. **Este detalle vale más que la mitad del modelo**, por
  costes e impuestos.

---

## 5. Asignación de pesos

Cinco métodos, de menos a más sofisticado. El sistema debe implementar varios y **comparar**.

### 5.1 Equal weight
`w_i = 1/N`. Baseline honesto. Muy difícil de batir out-of-sample, especialmente después de
costes (DeMiguel, Garlappi & Uppal, 2009: *"Optimal Versus Naive Diversification"* — 1/N bate
a Markowitz en la mayoría de datasets reales por error de estimación).

**Implicación:** cualquier método más complejo debe demostrar que bate a 1/N, y normalmente no
lo hace. Empezar por aquí.

### 5.2 Inverse volatility
`w_i ∝ 1/σ_i`, normalizado. Sólo necesita las volatilidades (estables) y no las correlaciones
(ruidosas). Excelente ratio calidad/complejidad.

### 5.3 Risk Parity (Equal Risk Contribution)
Buscar `w` tal que `w_i (Σw)_i` sea igual para todo i. Se resuelve con iteración de punto fijo:
```
repetir hasta converger:
    w_i ← w_i × (σ_p² / N) / (Σw)_i
    w   ← w / Σw
```
Converge rápido y son 30 líneas de C. Da carteras estables y con drawdowns menores.

### 5.4 Markowitz / Mean-Variance
```
maximizar   wᵀμ − (λ/2)·wᵀΣw
sujeto a    Σw = 1,  0 ≤ w_i ≤ w_max,  restricciones de sector
```
**Problema conocido:** es un "maximizador de errores de estimación". Pequeños errores en `μ`
producen carteras extremas y concentradas. Si se usa, es **obligatorio**:
- covarianza con shrinkage de Ledoit–Wolf
- restricciones de peso máximo (ya limita mucho el daño)
- no usar retornos históricos como `μ` (usar el score normalizado como proxy de retorno
  esperado relativo, escalado modestamente)

Solver: proyección de gradiente con restricciones de caja, o un QP activo-set sencillo.
Implementable en C sin librerías externas para N≤100.

### 5.5 Hierarchical Risk Parity (HRP) — López de Prado (2016) ✅
El método más interesante para este caso:
1. Matriz de distancias `d_ij = sqrt(0,5·(1−ρ_ij))`
2. Clustering jerárquico (single/ward linkage)
3. Quasi-diagonalización de Σ según el orden del dendrograma
4. Bisección recursiva asignando peso inversamente a la varianza de cada cluster

No requiere invertir la matriz de covarianzas (que es la fuente de inestabilidad de Markowitz),
y produce carteras que **out-of-sample** suelen batir tanto a Markowitz como a risk parity clásico.
~200 líneas de C. **Recomendado como método principal en fase 2.**

### 5.6 Black-Litterman (fase 3, opcional)
Parte de los pesos de equilibrio del mercado (capitalización) e incorpora tus "views"
(aquí: el score multifactor) con un nivel de confianza. Produce desviaciones suaves y
razonables en vez de las esquinas de Markowitz. Elegante, pero añade parámetros (`τ`, `Ω`)
que hay que elegir a ojo. No es prioritario.

### 5.7 Sizing por convicción y Kelly
`f* = (p·b − q)/b`. **Kelly completo es demasiado agresivo** para esto (drawdowns del 50%
son normales y la estimación de `p` es pura fantasía en acciones). Si se usa, **fracción de
Kelly ≤ 1/4** y como límite superior, nunca como objetivo. Mi recomendación: no usar Kelly;
usar límites duros de peso máximo, que consiguen el mismo efecto sin fingir precisión.

---

## 6. De pesos objetivo a órdenes: la capa de fricción

Esto es lo que casi ningún sistema casero hace y donde está el dinero real.

```
Para cada posición:
  drift_i = |w_actual_i − w_objetivo_i|

  Rebalancear SOLO si:
      drift_i > banda_absoluta (p.ej. 2 p.p.)   Y
      drift_i / w_objetivo_i > banda_relativa (p.ej. 25%)   Y
      valor_operacion > 40 × coste_fijo_operacion   (que la comisión no se coma el ajuste)

  Al vender, coste fiscal estimado = plusvalia_latente_FIFO × tipo_marginal
  Sólo vender si:  ganancia_esperada_por_mejora_de_score > coste_fiscal + comision + spread
```

Reglas adicionales:
- **Priorizar aportaciones nuevas** para corregir infrapesos antes que vender sobrepesos.
  Rebalancear "por flujo" es gratis fiscalmente. Es la técnica más infravalorada que existe.
- **Tax-loss harvesting** en diciembre: vender posiciones con pérdida latente para compensar
  plusvalías del año — ojo con la regla de los 2 meses (doc 08).
- **Lotes enteros y efectivo residual**: el optimizador da pesos continuos; hay que redondear
  a acciones enteras y reservar efectivo para comisiones.

---

## 7. Reglas de venta explícitas (se codifican, no se improvisan)

| Motivo | Condición | Acción |
|---|---|---|
| Deterioro de tesis | quality_percentil < 0,30 durante 2 trimestres | Vender |
| Score roto | score_percentil < 0,50 (histéresis) | Vender/reducir |
| Sobrevaloración | valoración en percentil > 0,95 de su propia historia de 10 años Y score cayendo | Reducir a media posición |
| Sobrepeso | w_i > 1,5 × w_max | Recortar al máximo |
| Alerta contable | M-Score se dispara o cambio de auditor + restatement | Revisión manual inmediata |
| Cambio estructural | Fusión, cambio de modelo de negocio, salida del índice | Revisión manual |
| **NO es motivo** | "ha bajado un 20%" | Nada. El precio solo no es señal |

Ese último punto es la razón de existir del sistema.

---

## 8. Salida: el informe de decisión

Para cada propuesta, el sistema debe mostrar **por qué**, no sólo qué:

```
ACME Corp (ACME.US) — Score 84/100 (percentil 96 sector Industriales)
  VALUE    78  │ EV/EBIT 11,2 (sector 16,4)  FCF yield 7,1%
  QUALITY  91  │ ROIC 18,3%  F-Score 8/9  Accruals -0,02
  MOMENTUM 62  │ 12-1m +14,2%  (sector +9,1%)
  LOW-VOL  55  │ σ 22,4%  β 0,94  MaxDD3a -31%
  GROWTH   79  │ CAGR ventas 5a 9,1%  R² 0,93
  ⚠ Z-Score 3,1 OK · M-Score -2,4 OK · dilución +0,4%
  Propuesta: COMPRAR 3,5% de cartera (18 acciones @ 142,30 €)
  Aporta +0,7% a riesgo total. Correlación media con cartera: 0,41
  Reverse DCF: el precio actual descuenta un crecimiento de FCF del 3,1% a 10 años
```

Un informe así es lo que convierte esto en una herramienta real y no en una caja negra.
