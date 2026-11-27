/* vec.h — array dinámico genérico sobre malloc/realloc.
 * Se usa donde el tamaño final no se conoce (parsing). Para el camino caliente
 * de cálculo se usan arrays de arena, que no crecen. */
#ifndef INVEST_VEC_H
#define INVEST_VEC_H

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define VEC(T) struct { T *data; size_t len, cap; }

/* Devuelve 0 si no pudo crecer. */
int vec_reserve_(void **data, size_t *cap, size_t need, size_t esz);

#define vec_init(v)   ((v)->data = NULL, (v)->len = 0, (v)->cap = 0)
#define vec_free(v)   (free((v)->data), (v)->data = NULL, (v)->len = 0, (v)->cap = 0)

#define vec_reserve(v, n) \
    vec_reserve_((void **)&(v)->data, &(v)->cap, (n), sizeof *(v)->data)

/* Devuelve 1 si ok, 0 si falló la reserva. */
#define vec_push(v, x) \
    (vec_reserve((v), (v)->len + 1) ? ((v)->data[(v)->len++] = (x), 1) : 0)

#define vec_at(v, i)  ((v)->data[(i)])
#define vec_last(v)   ((v)->data[(v)->len - 1])
#define vec_clear(v)  ((v)->len = 0)

#endif
