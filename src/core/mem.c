#include "mem.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Err arena_init(Arena *a, size_t cap, const char *name)
{
    if (!a || cap == 0) return ERR_ARG;
    a->base = (char *)malloc(cap);
    if (!a->base) return err_setf(ERR_MEM, "arena '%s': no hay memoria para %zu bytes",
                                  name ? name : "?", cap);
    a->cap = cap;
    a->used = 0;
    a->high_water = 0;
    a->name = name ? name : "arena";
    return OK;
}

void arena_free(Arena *a)
{
    if (!a) return;
    free(a->base);
    a->base = NULL;
    a->cap = a->used = a->high_water = 0;
}

static size_t align_up(size_t n, size_t align)
{
    return (n + align - 1) & ~(align - 1);
}

void *arena_alloc(Arena *a, size_t n, size_t align)
{
    if (!a || !a->base) return NULL;
    if (align == 0 || (align & (align - 1)) != 0) align = 16;
    size_t off = align_up(a->used, align);
    if (n > a->cap || off > a->cap - n) {
        err_setf(ERR_MEM, "arena '%s' agotada: pide %zu, quedan %zu de %zu",
                 a->name, n, a->cap - a->used, a->cap);
        return NULL;
    }
    void *p = a->base + off;
    a->used = off + n;
    if (a->used > a->high_water) a->high_water = a->used;
    memset(p, 0, n);
    return p;
}

void *arena_calloc(Arena *a, size_t count, size_t elem_size)
{
    if (elem_size != 0 && count > (size_t)-1 / elem_size) {
        err_setf(ERR_MEM, "arena '%s': desbordamiento en calloc", a ? a->name : "?");
        return NULL;
    }
    return arena_alloc(a, count * elem_size, 16);
}

size_t arena_mark(const Arena *a) { return a ? a->used : 0; }

void arena_release(Arena *a, size_t mark)
{
    if (a && mark <= a->used) a->used = mark;
}

void arena_reset(Arena *a) { if (a) a->used = 0; }

char *arena_strndup(Arena *a, const char *s, size_t n)
{
    if (!s) return NULL;
    char *p = (char *)arena_alloc(a, n + 1, 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *arena_strdup(Arena *a, const char *s)
{
    return s ? arena_strndup(a, s, strlen(s)) : NULL;
}

char *arena_sprintf(Arena *a, const char *fmt, ...)
{
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return NULL; }
    char *p = (char *)arena_alloc(a, (size_t)n + 1, 1);
    if (p) vsnprintf(p, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    return p;
}
