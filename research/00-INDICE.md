# Investigación: sistema de apoyo a la inversión en acciones (largo plazo)

Proyecto: aplicación de escritorio (`.exe`, núcleo en C) que ayude a **construir y mantener
una cartera de acciones a medio/largo plazo**: qué universo mirar, cómo puntuar candidatos,
cuánto peso darles, cuándo rebalancear o vender, y qué riesgo se está asumiendo.

No es un bot de trading. No es day trading. No ejecuta órdenes.

## Aviso importante

Esto es una herramienta de **análisis y soporte a la decisión**, no asesoramiento financiero.
Ningún número que produzca el sistema es una recomendación de compra o venta: es el resultado
de un modelo con supuestos explícitos que tú revisas. Las decisiones de inversión y sus
consecuencias fiscales y patrimoniales son tuyas. Yo (Claude) no soy asesor financiero
registrado y no voy a darte recomendaciones personalizadas de inversión; lo que sí puedo
hacer es construir contigo el sistema que las calcula de forma transparente y auditable.

## Índice

| # | Documento | Qué responde |
|---|-----------|--------------|
| 01 | [Objetivos y alcance](01-objetivos-y-alcance.md) | Qué hace y qué NO hace el sistema |
| 02 | [Marco teórico](02-marco-teorico-inversion.md) | Por qué funcionan (y cuándo no) value, quality, momentum, low-vol |
| 03 | [Métricas y fórmulas](03-metricas-y-formulas.md) | Todo lo calculable, con fórmula exacta |
| 04 | [Modelos cuantitativos](04-modelos-cuantitativos.md) | Scoring multifactor, optimización de cartera, sizing |
| 05 | [Fuentes de datos](05-fuentes-de-datos.md) | De dónde salen los datos, coste, límites, licencias |
| 06 | [Arquitectura software](06-arquitectura-software.md) | C + SQLite + libcurl, módulos, por qué C y dónde no |
| 07 | [Backtesting y validación](07-backtesting-y-validacion.md) | Cómo saber si el modelo sirve o me engaño |
| 08 | [Fiscalidad y operativa (España)](08-fiscalidad-y-operativa-es.md) | Retenciones, FIFO, 2 meses, IRPF, broker |
| 09 | [Roadmap](09-roadmap.md) | Plan por fases, entregables |
| 10 | [Riesgos y limitaciones](10-riesgos-y-limitaciones.md) | Dónde este sistema puede hacerte perder dinero |

## Resumen ejecutivo (si sólo lees una cosa)

1. **El sistema ganador para este caso no es predictivo, es disciplinario.** El alfa de un
   inversor particular a largo plazo no viene de predecir mejor, viene de: no pagar de más,
   no concentrarse sin querer, no vender en pánico, rebalancear con regla y minimizar
   costes/impuestos. El software debe imponer eso.
2. **Pipeline propuesto:** universo → filtros duros (liquidez, calidad contable, exclusiones)
   → puntuación multifactor cross-sectional (value, quality, momentum 12-1, low-vol, growth)
   → construcción de cartera con restricciones (máx. por posición/sector/país/divisa) →
   sizing por riesgo (vol target / risk parity o HRP) → informe de riesgo (vol, beta, MDD,
   VaR/CVaR, correlaciones, factor exposure) → reglas de venta y rebalanceo → contabilidad
   fiscal FIFO.
3. **Lenguaje:** C es perfectamente viable y te da un `.exe` sin dependencias pesadas, pero
   la parte de red/JSON en C es donde se pierde el tiempo. Recomendación: **núcleo de cálculo
   y motor de cartera en C99** (rápido, portable, auditable) + `libcurl` + `cJSON` + `SQLite`
   para datos, y **UI**: primero CLI + informes HTML generados (barato y potente), después
   GUI nativa Win32/Dear ImGui si la quieres.
4. **Datos:** empieza gratis y sin ataduras — **SEC EDGAR XBRL (`data.sec.gov`)** para
   fundamentales US (gratis, oficial, sin API key) + **Stooq/Yahoo/Tiingo free** para
   precios EOD. Sólo pasa a pago (EODHD ~20 €/mes o FMP) cuando el motor ya funcione y
   necesites Europa + ratios pre-calculados.
5. **Lo que más va a decidir el resultado no es el modelo, es el backtest honesto:**
   point-in-time data, sin survivorship bias, con costes, walk-forward. El documento 07 es
   el que evita que construyas algo que "gana" sólo en el pasado.
