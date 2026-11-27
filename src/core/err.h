/* err.h — convención de errores uniforme.
 * Ninguna función de librería llama a exit(); todas devuelven Err. */
#ifndef INVEST_ERR_H
#define INVEST_ERR_H

typedef enum {
    OK = 0,
    ERR_ARG,      /* argumento inválido del llamante */
    ERR_MEM,      /* sin memoria / arena agotada */
    ERR_IO,       /* fichero */
    ERR_HTTP,     /* red */
    ERR_PARSE,    /* formato inesperado */
    ERR_DATA,     /* dato incoherente (validación) */
    ERR_DB,       /* sqlite */
    ERR_MATH,     /* dominio numérico */
    ERR_CONFIG,
    ERR_NOTFOUND,
    ERR__COUNT
} Err;

const char *err_name(Err e);

/* Fija el mensaje de contexto y devuelve el mismo código, para usar en return. */
Err err_setf(Err e, const char *fmt, ...);
/* Último mensaje de contexto ("" si no hay). */
const char *err_msg(void);
void err_clear(void);

#define TRY(x)          do { Err e_ = (x); if (e_ != OK) return e_; } while (0)
#define TRY_GOTO(x, lbl) do { Err e_ = (x); if (e_ != OK) { rc = e_; goto lbl; } } while (0)

#endif
