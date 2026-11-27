/* mem.h — arena allocator.
 * El patrón de la app es "cargar → calcular → escribir → salir", que encaja con
 * arenas: se reserva en bloque y se libera de golpe. Elimina casi todos los bugs
 * de memoria y es más rápido que malloc en el camino caliente. */
#ifndef INVEST_MEM_H
#define INVEST_MEM_H

#include <stddef.h>
#include "err.h"

typedef struct Arena {
    char  *base;
    size_t cap;
    size_t used;
    size_t high_water;   /* máximo histórico, útil para dimensionar */
    const char *name;
} Arena;

Err   arena_init(Arena *a, size_t cap, const char *name);
void  arena_free(Arena *a);

/* Devuelve NULL si no cabe (el llamante devuelve ERR_MEM). Memoria a cero. */
void *arena_alloc(Arena *a, size_t n, size_t align);
void *arena_calloc(Arena *a, size_t count, size_t elem_size);

/* Marca / restaura: permite ámbitos anidados dentro de una misma arena. */
size_t arena_mark(const Arena *a);
void   arena_release(Arena *a, size_t mark);
void   arena_reset(Arena *a);

char  *arena_strdup(Arena *a, const char *s);
char  *arena_strndup(Arena *a, const char *s, size_t n);
char  *arena_sprintf(Arena *a, const char *fmt, ...);

#define ARENA_NEW(a, T)      ((T *)arena_alloc((a), sizeof(T), _Alignof(T)))
#define ARENA_ARR(a, T, n)   ((T *)arena_alloc((a), sizeof(T) * (size_t)(n), _Alignof(T)))

#endif
