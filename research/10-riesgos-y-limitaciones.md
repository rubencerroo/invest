# 10 — Riesgos y limitaciones

El documento incómodo. Léelo antes de escribir la primera línea de código.

---

## 1. Riesgos del propio sistema

### 1.1 Falsa precisión
Un informe que dice "valor intrínseco: 142,37 €" transmite una certeza que no existe. El
mismo DCF con un WACC 0,5 puntos distinto da 118 €. **Mitigación de diseño:** el sistema debe
mostrar **rangos y percentiles, nunca puntos**; y en el DCF, usar reverse DCF ("el precio
descuenta un crecimiento del 3,1%") en vez de un precio objetivo.

### 1.2 Overfitting silencioso
No hace falta hacer un grid search para sobreajustar. Basta con probar 3 ideas, quedarte con
la que mejor backtestea y repetirlo 10 veces a lo largo de meses. **Mitigación:** contador
automático y persistente del número de configuraciones evaluadas, y Deflated Sharpe en todos
los informes. Es incómodo por diseño.

### 1.3 Bugs que producen números plausibles
El peor tipo de bug en este dominio. Un error de signo en accruals no hace que el programa
falle: hace que compres empresas con peor calidad del beneficio durante tres años.
**Mitigación:** invariantes en tiempo de ejecución (doc 06, §5), contraste manual con fuente
externa en fase 1, y un `invest doctor` que valide la BD.

### 1.4 Dependencia de fuentes gratuitas frágiles
El endpoint de Yahoo puede dejar de funcionar mañana. **Mitigación:** adaptadores
intercambiables y **caché local completa** — el sistema debe seguir funcionando offline con
los datos ya descargados, aunque no se actualice.

### 1.5 Concentración de riesgo no evidente
Puedes tener 25 posiciones "diversificadas" que son todas el mismo trade (largo en tipos
bajos, largo en consumo US, largo en dólar). **Mitigación:** el sistema debe mostrar
exposición factorial y número efectivo de posiciones, no sólo el recuento.

### 1.6 Riesgo de modelo en la covarianza
Las correlaciones **suben hacia 1 exactamente en las crisis**, que es cuando importan. Toda
optimización de cartera basada en correlaciones históricas subestima el riesgo de cola.
**Mitigación:** además del VaR normal, calcular el riesgo en un escenario de correlación
estresada (todas las correlaciones = 0,8) y mostrar ambos.

### 1.7 El sistema como excusa
El riesgo más humano: usar el output como justificación de decisiones que ya querías tomar,
o como coartada cuando salen mal ("lo dijo el modelo"). El sistema no asume responsabilidad;
tú sí. **Mitigación:** registrar en un log inmutable cada decisión, la recomendación del
sistema, y si la seguiste o no. A los dos años ese log es el documento más valioso del proyecto.

---

## 2. Limitaciones estructurales (no se pueden arreglar con código)

1. **No puedes predecir el mercado.** Nada aquí lo intenta y nada debería.
2. **Los factores pueden dejar de funcionar.** Una vez publicados y arbitrados, las primas se
   reducen (McLean & Pontiff, 2016: el rendimiento de las anomalías cae ~32% tras publicarse).
   Estás explotando algo que puede estar ya explotado.
3. **20 años de datos son una muestra pequeña** para estimar primas de riesgo. El error
   estándar de un retorno medio anual con 20 años y σ=16% es ≈3,6 puntos. No puedes distinguir
   estadísticamente una prima del 2% de una del 0%.
4. **El sesgo de comportamiento no lo elimina el software.** Puedes ignorar la
   recomendación en marzo de 2029 cuando lleves un −35%. Ningún backtest mide eso.
5. **Un particular no puede replicar los costes de un fondo institucional**, ni acceder a
   datos point-in-time de calidad Compustat a precio razonable.
6. **El benchmark honesto es imbatible por casi todo el mundo.** El SPIVA muestra
   consistentemente que >85% de los gestores profesionales activos no baten a su índice a 10
   años. Tú no partes con ventaja sobre ellos, salvo en dos cosas reales: **no tienes presión
   de rendimiento trimestral y no tienes clientes que te retiren el dinero.** Ese es
   literalmente tu único borde estructural, y el sistema debe estar diseñado para explotarlo
   (horizonte largo, baja rotación, aguante en drawdowns), no para desperdiciarlo.

---

## 3. Riesgos de proyecto

| Riesgo | Probabilidad | Mitigación |
|---|---|---|
| Abandono por longitud | **Alta** | Fases con entregable útil; la fase 2 ya aporta valor sola |
| El mapeo XBRL resulta más duro de lo previsto | Alta | Empezar con 50 tickers y 20 campos; ampliar después |
| Pelearse con C en la parte de red/JSON | Media | Usar libcurl + cJSON sin heroísmos; no escribir un parser propio |
| Datos malos que corrompen todo en silencio | Media | `validate.c` desde el día 1, no al final |
| Construir el modelo perfecto y no usarlo nunca | Media | Empezar a llevar la cartera real en el sistema en fase 2 |
| Sobreingeniería (GUI, ML, microservicios) | **Alta** | El roadmap dice explícitamente qué no hacer |

---

## 4. Señales de alarma durante el desarrollo

Si observas cualquiera de estas, para y revisa:

- 🚩 El backtest da > 20% anual → busca el bug, no descorches nada.
- 🚩 El rendimiento se desploma al retrasar las señales un mes → look-ahead bias.
- 🚩 El modelo funciona en US y falla completamente en Europa → sobreajuste, no un
  "mercado diferente".
- 🚩 Quitar las 3 mejores posiciones elimina todo el exceso de rentabilidad → fue suerte.
- 🚩 Has cambiado los pesos de los factores más de dos veces mirando el backtest → reinicia
  con pesos a priori.
- 🚩 El sistema propone rotar > 60% de la cartera al año → el módulo de costes fiscales no
  está funcionando.
- 🚩 Te descubres buscando la manera de justificar una compra que ya habías decidido → el
  sistema ha dejado de ser una herramienta.

---

## 5. Aviso final

Este sistema es una herramienta de análisis y control de riesgo. **No es asesoramiento
financiero, no garantiza rentabilidades, y no sustituye a un asesor.** Los resultados pasados
—simulados o reales— no predicen los futuros. Invertir en acciones puede producir pérdidas
permanentes de capital, incluida la totalidad de lo invertido en una posición concreta.

Y una consideración previa que ningún software resuelve: antes de una cartera de acciones
individuales conviene tener resuelto el fondo de emergencia, las deudas caras y el horizonte
real del dinero que vas a invertir. Ninguna optimización de cartera compensa invertir dinero
que vas a necesitar en dos años.
