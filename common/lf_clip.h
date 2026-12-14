/* Clip files: frames recorded by host/camsend.py --record and replayed by camrx -r (Requirement 1.4).
 *
 *   file header: 8 bytes "LFCLIP1\n", uint32 version (1), uint32 frame count (0 if unknown)
 *   per frame:   uint64 offset_ns (capture time minus the first frame's capture time, host clock),
 *                struct lf_frame_hdr, payload_len bytes of payload
 * Little-endian. Replay publishes each frame at its original offset, stamped with the QNX arrival time.
 */
#ifndef LF_CLIP_H
#define LF_CLIP_H

#include <stdint.h>


#ifdef __cplusplus
extern "C" {
#endif
#define LF_CLIP_MAGIC "LFCLIP1\n"
#define LF_CLIP_VERSION 1u

struct lf_clip_file_hdr {
    char magic[8];
    uint32_t version;
    uint32_t frames;
};

_Static_assert(sizeof(struct lf_clip_file_hdr) == 16, "lf_clip_file_hdr");

#ifdef __cplusplus
}
#endif

#endif
