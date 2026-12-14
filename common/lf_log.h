/* Logging: slog2 on QNX (read with `slog2info -b <name>`), stderr on other systems.
 * Not for periodic loops on the safety path: slog2f is non-blocking, but formatting costs CPU, so log
 * events, not every cycle. */
#ifndef LF_LOG_H
#define LF_LOG_H


#ifdef __cplusplus
extern "C" {
#endif
enum lf_log_level {
    LF_LOG_ERROR = 2,   /* same values as SLOG2_ERROR .. SLOG2_DEBUG1 */
    LF_LOG_WARNING = 3,
    LF_LOG_INFO = 5,
    LF_LOG_DEBUG = 6,
};

/* Registers the slog2 buffer set "name". If also_stderr is non-zero (or the environment variable
 * LF_LOG_STDERR=1 is set) every message is printed to stderr too. Returns 0, or -1 if slog2 registration
 * failed (logging then falls back to stderr only). */
int lf_log_init(const char *name, int also_stderr);

void lf_log(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#define LF_ERR(...) lf_log(LF_LOG_ERROR, __VA_ARGS__)
#define LF_WARN(...) lf_log(LF_LOG_WARNING, __VA_ARGS__)
#define LF_INFO(...) lf_log(LF_LOG_INFO, __VA_ARGS__)
#define LF_DEBUG(...) lf_log(LF_LOG_DEBUG, __VA_ARGS__)

#ifdef __cplusplus
}
#endif

#endif
