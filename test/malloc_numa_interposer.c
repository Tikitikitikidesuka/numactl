/* Memory allocation interposer to test for malloc recursion on initialization (See issue `#55`). */
#define _GNU_SOURCE

#include <numa.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static __thread int malloc_depth;

typedef struct {
    size_t total_size;
    max_align_t _align;
} alloc_header;

void *malloc(const size_t __size) {
    malloc_depth++;
    if (malloc_depth > 64) {
        write(STDERR_FILENO, "malloc recursion detected\n", 26);
        _exit(1);
    }

    // Trigger libnuma init from malloc. If libnuma itself still needs malloc
    // for cpumask setup, this path recurses and the depth guard trips.
    (void) numa_num_configured_cpus();
    malloc_depth--;

    // Check size overflow
    if (__size > SIZE_MAX - sizeof(alloc_header))
        return NULL;

    const size_t total_size = __size + sizeof(alloc_header);

    void *ptr = mmap(
        NULL,
        total_size,
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0
    );

    if (ptr == MAP_FAILED) {
        return NULL;
    }

    alloc_header *header = ptr;
    header->total_size = total_size;

    return header + 1;
}

void *calloc(const size_t __nmemb, const size_t __size) {
    if (__size != 0 && __nmemb > SIZE_MAX / __size)
        return NULL;

    const size_t total_size = __nmemb * __size;

    void *ptr = malloc(total_size);
    if (!ptr)
        return NULL;

    memset(ptr, 0, total_size);

    return ptr;
}

void *realloc(void *__ptr, size_t __size) {
    if (!__ptr)
        return malloc(__size);

    if (__size == 0) {
        free(__ptr);
        return NULL;
    }

    const alloc_header *old_header = (alloc_header *) __ptr - 1;

    const size_t old_total_size = old_header->total_size;
    const size_t old_size = old_total_size - sizeof(alloc_header);

    // If shrinking, return the same pointer
    if (__size <= old_size)
        return __ptr;

    // Allocate new block
    void *new_ptr = malloc(__size);
    if (!new_ptr)
        return NULL; // old ptr still valid

    // Copy old data
    memcpy(new_ptr, __ptr, old_size);

    // Free old pointer
    free(__ptr);

    return new_ptr;
}

void free(void *__ptr) {
    if (!__ptr) return;
    alloc_header *header = (alloc_header *) __ptr - 1;
    munmap(header, header->total_size);
}
