/* money.h — leer cantidades de dinero escritas por una persona.
 *
 * Esto existe por un fallo que hacía la aplicación inútil sin avisar: escribir
 * "1.000" en el campo de dinero disponible daba UN EURO, porque `atof` para en
 * el punto y devuelve 1,0. El usuario ponía mil euros, el sistema calculaba con
 * uno, no salía ninguna orden, y no había ningún mensaje que lo explicara.
 *
 * En España se escribe 1.000,50. En inglés, 1,000.50. Y mucha gente escribe
 * 1000.50 o 1000,50 sin separador de miles. Las cuatro formas tienen que
 * funcionar, porque el usuario no tiene por qué saber cuál espera el programa.
 *
 * Regla: si aparecen los dos separadores, el ÚLTIMO es el decimal. Si sólo hay
 * uno, es decimal salvo que vaya seguido de exactamente tres cifras y haya
 * dígitos delante, en cuyo caso es separador de miles ("1.000" son mil).
 *
 * Queda una ambigüedad real e irreducible: "0,500" puede ser medio euro o
 * quinientos. Por eso `money_format` existe y por eso la interfaz SIEMPRE
 * muestra lo que ha entendido: la ambigüedad se resuelve enseñándosela al
 * usuario, no adivinando en silencio. */
#ifndef INVEST_MONEY_H
#define INVEST_MONEY_H

#include <stdbool.h>
#include <stddef.h>
#include "../portfolio/lots.h"

/* Devuelve la cantidad en céntimos. `ok` indica si se ha entendido algo; una
 * cadena vacía o sin dígitos devuelve 0 con ok = false.
 * Tolera espacios, el símbolo del euro, "EUR" y el signo. */
Cents money_parse(const char *s, bool *ok);

/* Formatea en estilo español: 1.234,56. Para devolverle al usuario lo que el
 * sistema ha entendido de lo que escribió. */
const char *money_format(Cents c, char *buf, size_t n);

/* Cantidad de titulos. Con fracciones, "0 titulos" es una mentira: hay que
 * ensenar los decimales que de verdad se compran. */
const char *qty_format(double q, char *buf, size_t n);

#endif
