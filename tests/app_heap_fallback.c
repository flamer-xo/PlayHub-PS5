/* Verify the generated PS5 app_heap.c falls back cleanly without returning NULL or trapping. */
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

extern void *__wrap_malloc(size_t size);
extern void __wrap_free(void *address);
extern void hui_heap_capacity(size_t *size, size_t *flexible_before, size_t *flexible_after);

static size_t mock_available = 448u * 1024u * 1024u;
static size_t mock_max_map = 192u * 1024u * 1024u;
static size_t mock_tried[8];
static size_t mock_tried_count = 0;
static int mock_fake_base;

void *__real_malloc(size_t size) { (void)size; return NULL; }
void *__real_calloc(size_t count, size_t size) { (void)count; (void)size; return NULL; }
void *__real_realloc(void *p, size_t size) { (void)p; (void)size; return NULL; }
void __real_free(void *p) { (void)p; }
int __real_posix_memalign(void **p, size_t a, size_t s) { (void)p; (void)a; (void)s; return ENOMEM; }
size_t __real_malloc_usable_size(const void *p) { (void)p; return 0; }

int sceKernelAvailableFlexibleMemorySize(size_t *size) {
    if (size) *size = mock_available;
    return 0;
}

void *mock_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    (void)addr; (void)prot; (void)flags; (void)fd; (void)off;
    if (mock_tried_count < 8) mock_tried[mock_tried_count++] = len;
    if (len > mock_max_map) return MAP_FAILED;
    return &mock_fake_base;
}

int mock_munmap(void *addr, size_t len) { (void)addr; (void)len; return 0; }

void *sceLibcMspaceCreate(const char *name, void *base, size_t size, unsigned flags) {
    (void)name; (void)flags;
    return (base && size >= 192u * 1024u * 1024u) ? base : NULL;
}
void *sceLibcMspaceMalloc(void *m, size_t size) { return (m && size) ? (void *)&mock_fake_base : NULL; }
void *sceLibcMspaceCalloc(void *m, size_t c, size_t s) { (void)m; (void)c; (void)s; return NULL; }
void *sceLibcMspaceRealloc(void *m, void *p, size_t s) { (void)m; (void)p; (void)s; return NULL; }
void sceLibcMspaceFree(void *m, void *p) { (void)m; (void)p; }
int sceLibcMspacePosixMemalign(void *m, void **p, size_t a, size_t s) { (void)m; (void)p; (void)a; (void)s; return ENOMEM; }
size_t sceLibcMspaceMallocUsableSize(const void *p) { return p ? 1652564u : 0u; }

int main(void) {
    /* Exact startup allocation that trapped at RIP 0x410639 (launch_png 1,652,564 bytes). */
    void *ptr = __wrap_malloc(1652564u);
    assert(ptr != NULL);
    size_t cap = 0, before = 0, after = 0;
    hui_heap_capacity(&cap, &before, &after);
    assert(cap == 192u * 1024u * 1024u);
    assert(before == 448u * 1024u * 1024u);
    assert(mock_tried_count == 4);
    assert(mock_tried[0] == 320u * 1024u * 1024u);
    assert(mock_tried[1] == 256u * 1024u * 1024u);
    assert(mock_tried[2] == 224u * 1024u * 1024u);
    assert(mock_tried[3] == 192u * 1024u * 1024u);
    __wrap_free(ptr);
    puts("PASS: generated app_heap.c fell back 320->256->224->192 MiB and served launch_png allocation");
    return 0;
}
