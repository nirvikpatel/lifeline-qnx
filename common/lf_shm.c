#include "lf_shm.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* Sequence lock after H.-J. Boehm, "Can seqlocks get along with programming language memory models?"
 * (2012): odd store, release fence, data, release store; reader: acquire load, data, acquire fence,
 * relaxed load. The data copy itself uses memcpy; on x86_64 plain loads and stores are not torn per byte,
 * and a racing copy is discarded by the sequence check. */

void lf_seq_write_begin(lf_seqlock *l)
{
    uint32_t s = atomic_load_explicit(&l->seq, memory_order_relaxed);
    atomic_store_explicit(&l->seq, s + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
}

void lf_seq_write_end(lf_seqlock *l)
{
    uint32_t s = atomic_load_explicit(&l->seq, memory_order_relaxed);
    atomic_store_explicit(&l->seq, s + 1u, memory_order_release);
}

uint32_t lf_seq_peek(const lf_seqlock *l)
{
    return atomic_load_explicit(&((lf_seqlock *)l)->seq, memory_order_acquire);
}

int lf_seq_read(const lf_seqlock *l, void *dst, const void *src, size_t n, unsigned max_tries)
{
    _Atomic uint32_t *seq = &((lf_seqlock *)l)->seq;
    for (unsigned i = 0; i < max_tries; i++) {
        uint32_t s1 = atomic_load_explicit(seq, memory_order_acquire);
        if (s1 & 1u) continue;
        memcpy(dst, src, n);
        atomic_thread_fence(memory_order_acquire);
        uint32_t s2 = atomic_load_explicit(seq, memory_order_relaxed);
        if (s1 == s2) return 0;
    }
    return -1;
}

int lf_shm_create(const char *name, size_t size, void **out)
{
    int fd = shm_open(name, O_RDWR | O_CREAT, 0644);
    if (fd < 0) return -1;
    /* shm_open's mode is filtered by the umask; readers under other user IDs need read access. */
    if (fchmod(fd, 0644) != 0 || ftruncate(fd, (off_t)size) != 0) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    int e = errno;
    close(fd);
    if (p == MAP_FAILED) {
        errno = e;
        return -1;
    }
    /* All regions start with { magic, version }. */
    uint32_t *hdr = p;
    hdr[0] = LF_SHM_MAGIC;
    hdr[1] = LF_SHM_VERSION;
    *out = p;
    return 0;
}

int lf_shm_open_ro(const char *name, size_t size, const void **out)
{
    int fd = shm_open(name, O_RDONLY, 0);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    if ((size_t)st.st_size < size) {
        close(fd);
        errno = EPROTO;
        return -1;
    }
    void *p = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
    int e = errno;
    close(fd);
    if (p == MAP_FAILED) {
        errno = e;
        return -1;
    }
    const uint32_t *hdr = p;
    if (hdr[0] != LF_SHM_MAGIC || hdr[1] != LF_SHM_VERSION) {
        munmap(p, size);
        errno = EPROTO;
        return -1;
    }
    *out = p;
    return 0;
}

void lf_shm_unmap(const void *p, size_t size)
{
    if (p) munmap((void *)p, size);
}
