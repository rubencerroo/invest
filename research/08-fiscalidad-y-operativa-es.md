# 08 — Fiscalidad y operativa en España

> Esto no es asesoramiento fiscal. Es la descripción de las reglas que el software debe
> modelar. Antes de tomar decisiones con impacto fiscal real, contrasta con un asesor y con
> la normativa vigente del ejercicio.

Por qué está aquí: **los impuestos son el mayor coste de una estrategia con rotación**, mayor
que las comisiones en un orden de magnitud. Un sistema que optimiza el score y ignora el
impuesto está optimizando lo secundario.

---

## 1. Base del ahorro (IRPF) — escala 2026

Ganancias patrimoniales, dividendos e intereses tributan en la **base del ahorro**, escala
estatal única (sin componente autonómico):

| Tramo | Tipo |
|---|---|
| Hasta 6.000 € | 19 % |
| 6.000 – 50.000 € | 21 % |
| 50.000 – 200.000 € | 23 % |
| 200.000 – 300.000 € | 27 % |
| Más de 300.000 € | 30 % |

El tipo es **marginal por tramos**, no un tipo único. El software debe calcular el marginal
efectivo dado el resto de rendimientos del ahorro del año, porque es ese marginal el que entra
en la decisión "¿me compensa vender?".

País Vasco y Navarra tienen normativa foral propia con escalas distintas: parametrizarlo.

---

## 2. Reglas que cambian las decisiones del algoritmo

### 2.1 FIFO obligatorio
Al vender acciones homogéneas, se consideran vendidas **las adquiridas primero**. No puedes
elegir el lote (a diferencia de EE. UU.). Consecuencia directa: si acumulaste una posición
durante años, vender una parte realiza la plusvalía más antigua, que suele ser la mayor.
**El motor debe llevar contabilidad por lotes FIFO y calcular la plusvalía exacta de cualquier
venta parcial antes de proponerla.**

### 2.2 Regla de los dos meses (antiaplicación de pérdidas)
No se puede computar una **pérdida** patrimonial si se recompran valores **homogéneos** dentro
de los **2 meses anteriores o posteriores** a la venta (valores cotizados; 1 año para no
cotizados). La pérdida no se pierde: queda **diferida** hasta que se transmitan definitivamente.

Impacto directo: un rebalanceo que venda y recompre el mismo valor puede anular una pérdida
fiscal que pensabas aprovechar. **El motor debe bloquear recompras dentro de la ventana de
2 meses** y avisar.

### 2.3 Compensación de pérdidas y ganancias
- Ganancias y pérdidas patrimoniales se compensan entre sí sin límite dentro del año.
- Si el saldo es negativo, se compensa con **rendimientos del capital mobiliario** (dividendos,
  intereses) hasta el **25%** de ese saldo positivo.
- El remanente se arrastra **4 años**.
El software debe llevar el saldo de pérdidas pendientes por año y usarlo en el cálculo del
coste fiscal marginal — vender con ganancia cuando tienes pérdidas acumuladas puede costar 0.

### 2.4 Dividendos y retención en origen
El dividendo extranjero sufre retención en el país de origen **y** tributa en España, con
deducción por doble imposición limitada al tipo del convenio.

| País | Retención estándar | Con convenio/formulario |
|---|---|---|
| EE. UU. | 30 % | **15 % con W-8BEN** ← imprescindible presentarlo al broker |
| Francia | 25–28 % | 15 % (recuperación engorrosa) |
| Alemania | 26,375 % | 15 % (recuperación engorrosa) |
| Suiza | 35 % | 15 % (recuperación lenta) |
| Reino Unido | 0 % | 0 % ✅ |
| Países Bajos | 15 % | 15 % |
| España | 19 % a cuenta | — |

El exceso sobre el tipo del convenio **sólo se recupera solicitándolo al fisco extranjero**,
lo cual para importes pequeños no compensa: se pierde. **Consecuencia de diseño:** el sistema
debe calcular el **dividend yield neto real por país** en el score de dividendo, no el bruto.
Una acción suiza con 4% bruto y otra británica con 3,4% bruto dan lo mismo neto.

### 2.5 Obligaciones informativas
- **Modelo D-6**: derogado desde 2023 para la mayoría de casos; verificar situación actual.
- **Modelo 720**: bienes en el extranjero > 50.000 €. Las acciones depositadas en un broker
  extranjero (p.ej. IBKR Irlanda) **cuentan**. Sanciones históricamente muy duras (aunque el
  TJUE tumbó parte del régimen sancionador en 2022). El sistema debe poder generar el informe
  de saldos a 31/12 y el valor medio del 4º trimestre.
- **Modelo 100** (Renta): el broker español da información fiscal hecha; el extranjero no.
  El sistema debe generar un CSV con todas las operaciones del año listo para volcar.
- **Impuesto sobre Transacciones Financieras (ITF español, "tasa Tobin")**: 0,2% sobre la
  **compra** de acciones de empresas españolas con capitalización > 1.000 M€. Se paga aunque
  compres desde un broker extranjero. **Hay que modelarlo en el coste de compra del IBEX.**
- Otros ITF: Francia 0,3% (empresas > 1.000 M€), Italia 0,1%. Modelarlos igual.

---

## 3. Modelo de coste fiscal para el optimizador

Esto es lo que convierte todo lo anterior en código útil:

```
coste_venta(posición, cantidad) =
      comisión_broker
    + spread × valor
    + (si divisa ≠ EUR) coste_fx × valor
    + max(0, plusvalía_FIFO(posición, cantidad) − pérdidas_compensables_disponibles)
        × tipo_marginal_ahorro_estimado

beneficio_esperado_cambio = (score_nuevo − score_actual) × sensibilidad_score_a_retorno
                            × horizonte_esperado_años × valor

decisión: cambiar SOLO si  beneficio_esperado_cambio > coste_venta + coste_compra
```

`sensibilidad_score_a_retorno` se estima del backtest (cuánto retorno anual extra da un decil
de score). Es un número modesto — normalmente entre 0,5 y 2 puntos anuales por decil. Al meter
eso en la fórmula, **la mayoría de rotaciones propuestas por el score dejan de merecer la pena**.
Ese es precisamente el resultado correcto y la principal aportación práctica de este módulo.

---

## 4. Elección de broker (factores que el sistema debe poder parametrizar)

| Factor | Por qué importa |
|---|---|
| Comisión por operación | Con carteras pequeñas, un mínimo de 8 € hace inviable rebalancear |
| Coste de cambio de divisa | 0,5% por conversión es más caro que la comisión. Cuentas multidivisa lo evitan |
| Custodia / inactividad | Erosiona silenciosamente |
| **Retención fiscal automatizada / W-8BEN** | Diferencia 15 puntos en el dividendo US |
| **Información fiscal para España** | Un broker español te da todo hecho; uno extranjero implica modelo 720 y calcularlo tú |
| Segregación de activos y jurisdicción | Riesgo de contraparte; fondo de garantía (20.000 € UE, 500k$ SIPC US) |
| API o exportación CSV | **Necesario para que el sistema lea tus operaciones** sin teclearlas |

Ese último punto es de diseño: el sistema debe **importar** el CSV de operaciones del broker
(un adaptador por broker), no depender de introducción manual. Y **nunca** debe conectarse
para ejecutar órdenes — sólo lectura, y preferiblemente sólo desde ficheros exportados.

---

## 5. Lo que el módulo `tax_es` debe implementar

```c
// lots.c — trazabilidad FIFO
Err lots_buy (Book*, int ticker, i64 qty, i64 price_cents, i64 fees, Date d, Currency, double fx);
Err lots_sell(Book*, int ticker, i64 qty, i64 price_cents, i64 fees, Date d, /*out*/ Gain *g);
// g contiene: plusvalía por lote, antigüedad, y si hay recompra en ventana de 2 meses

// tax_es.c
double tax_marginal_rate(double ahorro_acumulado_anyo);
i64    tax_cost_of_sale (const Book*, int ticker, i64 qty, Date d);
bool   tax_wash_sale_block(const Book*, int ticker, Date d);   // regla 2 meses
double tax_net_dividend_yield(double gross, Country origen, bool w8ben);
i64    tax_itf_on_buy(int ticker, i64 value_cents);            // Tobin ES/FR/IT
Err    tax_report_year(const Book*, int year, const char *csv_out);
Err    tax_model720_report(const Book*, int year, const char *csv_out);
```

---

## 6. Dos consecuencias estratégicas que salen de todo esto

1. **La rotación es el enemigo.** Con un marginal del 21%, una estrategia que rota el 100%
   anual necesita batir a una buy-and-hold por más de 2 puntos sólo para empatar después de
   impuestos. Esto refuerza la histéresis, las bandas anchas de rebalanceo y el rebalanceo
   por aportación nueva (doc 04, §6).
2. **El rebalanceo por flujo es casi gratis.** Dirigir el dinero nuevo a las posiciones
   infraponderadas consigue el 70–80% del efecto de un rebalanceo completo con 0 € de coste
   fiscal. **El sistema debe preferir siempre esta vía y sólo proponer ventas cuando el flujo
   no basta.**
