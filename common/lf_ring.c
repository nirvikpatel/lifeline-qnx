#include "lf_ring.h"

#include <string.h>

#include "lf_shm.h"

const void *lf_ring_open(void)
{
    const void *p;
    if (lf_shm_open_ro(LF_SHM_FRAMES, sizeof(struct lf_shm_frames), &p) != 0) return NULL;
    return p;
}

void lf_ring_close(const void *ring)
{
    lf_shm_unmap(ring, sizeof(struct lf_shm_frames));
}

int lf_ring_connected(const void *ring)
{
    const struct lf_shm_frames *r = ring;
    return (int)atomic_load(&((struct lf_shm_frames *)r)->connected);
}

int lf_ring_read_latest(const void *ring, uint64_t *last_published, struct lf_frame_meta *m, uint8_t *buf,
                        size_t cap)
{
    struct lf_shm_frames *r = (struct lf_shm_frames *)ring;
    uint64_t pub = atomic_load(&r->published);
    if (pub == *last_published) return 0;
    uint32_t idx = atomic_load(&r->latest) % LF_FRAME_SLOTS;
    const struct lf_frame_slot *s = &r->slot[idx];
    /* Header fields first (small copy), then the payload, both checked against the same sequence value. */
    for (int attempt = 0; attempt < 3; attempt++) {
        uint32_t s1 = lf_seq_peek(&s->lock);
        if (s1 & 1u) continue;
        struct lf_frame_meta t;
        t.frame_seq = s->frame_seq;
        t.format = s->format;
        t.width = s->width;
        t.height = s->height;
        t.reserved = 0;
        t.len = s->len;
        t.arrival_ns = s->arrival_ns;
        t.published = pub;
        if (t.len == 0 || t.len > cap) return -1;
        memcpy(buf, s->payload, t.len);
        atomic_thread_fence(memory_order_acquire);
        if (lf_seq_peek(&s->lock) != s1) continue;
        *m = t;
        *last_published = pub;
        return 1;
    }
    return -1;
}
