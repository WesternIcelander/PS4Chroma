#include "pages.h"

#include <stdint.h>
#include <string.h>

#include <orbis/libkernel.h>

#define PROT_RW_     3
#define MAP_PRIVATE_ 2
#define MAP_ANON_    0x1000
#define PAGE_        0x4000
#define HEADER_      16

void *pages_realloc(void *p, size_t size)
{
    size_t have = p ? *(size_t *)((char *)p - HEADER_) : 0;
    if (p && size + HEADER_ <= have)
        return p;
    size_t want = (size + HEADER_ + PAGE_ - 1) & ~(size_t)(PAGE_ - 1);
    void *block = NULL;
    if (sceKernelMmap(NULL, want, PROT_RW_, MAP_PRIVATE_ | MAP_ANON_, -1, 0, &block) != 0 || !block)
        return NULL;
    *(size_t *)block = want;
    char *q = (char *)block + HEADER_;
    if (p) {
        memcpy(q, p, have - HEADER_);
        sceKernelMunmap((char *)p - HEADER_, have);
    }
    return q;
}

void pages_free(void *p)
{
    if (p)
        sceKernelMunmap((char *)p - HEADER_, *(size_t *)((char *)p - HEADER_));
}
