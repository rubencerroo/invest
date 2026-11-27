#include "vec.h"

int vec_reserve_(void **data, size_t *cap, size_t need, size_t esz)
{
    if (need <= *cap) return 1;
    size_t ncap = *cap ? *cap * 2 : 16;
    while (ncap < need) {
        if (ncap > (size_t)-1 / 2) return 0;
        ncap *= 2;
    }
    if (esz != 0 && ncap > (size_t)-1 / esz) return 0;
    void *p = realloc(*data, ncap * esz);
    if (!p) return 0;
    *data = p;
    *cap = ncap;
    return 1;
}
