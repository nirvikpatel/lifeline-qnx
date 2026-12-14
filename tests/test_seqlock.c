/* Sequence lock and shared-memory region tests (run on the QNX VM). */
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/mman.h>

#include "lf_shm.h"
#include "lf_test.h"
#include "lf_time.h"

struct payload {
    uint64_t v[64]; /* 512 bytes: every element equal in a consistent snapshot */
};

static void test_basic_read(void)
{
    lf_seqlock l = { 0, 0 };
    struct payload src, dst;
    lf_seq_write_begin(&l);
    CHECK(lf_seq_peek(&l) & 1u);
    for (int i = 0; i < 64; i++) src.v[i] = 7;
    lf_seq_write_end(&l);
    CHECK_INT(lf_seq_peek(&l), 2);
    CHECK_INT(lf_seq_read(&l, &dst, &src, sizeof src, 4), 0);
    CHECK_INT(dst.v[0], 7);
    CHECK_INT(dst.v[63], 7);
}

static void test_stuck_writer_fails(void)
{
    lf_seqlock l = { 0, 0 };
    struct payload src = { { 0 } }, dst;
    lf_seq_write_begin(&l); /* never ended: reader must give up instead of returning torn data */
    CHECK_INT(lf_seq_read(&l, &dst, &src, sizeof src, 1000), -1);
}

static lf_seqlock g_lock;
static struct payload g_data;
static atomic_int g_stop;

static void *writer(void *arg)
{
    (void)arg;
    uint64_t n = 0;
    while (!atomic_load(&g_stop)) {
        n++;
        lf_seq_write_begin(&g_lock);
        for (int i = 0; i < 64; i++) g_data.v[i] = n;
        lf_seq_write_end(&g_lock);
    }
    return NULL;
}

static void test_concurrent_no_torn_reads(void)
{
    pthread_t t;
    atomic_store(&g_stop, 0);
    CHECK_INT(pthread_create(&t, NULL, writer, NULL), 0);
    uint64_t end = lf_now_ns() + 1000000000ull, reads = 0, torn = 0, gave_up = 0, last = 0, backwards = 0;
    while (lf_now_ns() < end) {
        struct payload d;
        if (lf_seq_read(&g_lock, &d, &g_data, sizeof d, 1000) != 0) {
            gave_up++;
            continue;
        }
        reads++;
        for (int i = 1; i < 64; i++)
            if (d.v[i] != d.v[0]) {
                torn++;
                break;
            }
        if (d.v[0] < last) backwards++;
        last = d.v[0];
    }
    atomic_store(&g_stop, 1);
    pthread_join(t, NULL);
    printf("  concurrent: %llu consistent reads, %llu gave up, writer reached %llu\n", (unsigned long long)reads,
           (unsigned long long)gave_up, (unsigned long long)g_data.v[0]);
    CHECK(reads > 1000);
    CHECK_INT(torn, 0);
    CHECK_INT(backwards, 0);
}

static void test_shm_regions(void)
{
    const char *name = "/lifeline_test_region";
    shm_unlink(name);
    const void *ro;
    errno = 0;
    CHECK_INT(lf_shm_open_ro(name, sizeof(struct lf_shm_vehicle), &ro), -1);
    CHECK_INT(errno, ENOENT);

    void *rw;
    CHECK_INT(lf_shm_create(name, sizeof(struct lf_shm_vehicle), &rw), 0);
    struct lf_shm_vehicle *w = rw;
    lf_seq_write_begin(&w->lock);
    w->st.speed_mps = 25.0f;
    w->st.step = 42;
    lf_seq_write_end(&w->lock);

    CHECK_INT(lf_shm_open_ro(name, sizeof(struct lf_shm_vehicle), &ro), 0);
    const struct lf_shm_vehicle *r = ro;
    struct lf_vehicle_state st;
    CHECK_INT(lf_seq_read(&r->lock, &st, &r->st, sizeof st, 4), 0);
    CHECK_INT(st.step, 42);
    CHECK_NEAR(st.speed_mps, 25.0, 0.0);
    lf_shm_unmap(ro, sizeof(struct lf_shm_vehicle));

    /* Too small a region (wrong struct version on one side) is refused. */
    CHECK_INT(lf_shm_open_ro(name, sizeof(struct lf_shm_vehicle) + 4096, &ro), -1);
    CHECK_INT(errno, EPROTO);

    lf_shm_unmap(rw, sizeof(struct lf_shm_vehicle));
    CHECK_INT(shm_unlink(name), 0);
}

static void test_frame_region_size(void)
{
    /* 4 slots of 1280x720x3 plus headers: about 11 MB, created once by camrx. */
    CHECK(sizeof(struct lf_shm_frames) > 4u * LF_FRAME_MAX_PAYLOAD);
    CHECK(sizeof(struct lf_shm_frames) < 4u * LF_FRAME_MAX_PAYLOAD + 4096u);
}

int main(void)
{
    RUN(test_basic_read);
    RUN(test_stuck_writer_fails);
    RUN(test_concurrent_no_torn_reads);
    RUN(test_shm_regions);
    RUN(test_frame_region_size);
    TEST_DONE("test_seqlock");
}
