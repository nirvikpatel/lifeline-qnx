#include "lf_log.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __QNX__
#include <sys/slog2.h>
static slog2_buffer_t g_buf;
static int g_slog2_ok;
#endif

static int g_stderr = 1; /* until lf_log_init: stderr only */
static char g_name[32] = "lifeline";

int lf_log_init(const char *name, int also_stderr)
{
    snprintf(g_name, sizeof g_name, "%s", name ? name : "lifeline");
    const char *env = getenv("LF_LOG_STDERR");
    g_stderr = also_stderr || (env && strcmp(env, "1") == 0);
#ifdef __QNX__
    slog2_buffer_set_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.num_buffers = 1;
    cfg.buffer_set_name = g_name;
    cfg.verbosity_level = SLOG2_DEBUG1;
    cfg.buffer_config[0].buffer_name = "main";
    cfg.buffer_config[0].num_pages = 4;
    if (slog2_register(&cfg, &g_buf, 0) == 0) {
        g_slog2_ok = 1;
        return 0;
    }
    g_stderr = 1;
    fprintf(stderr, "%s: slog2_register failed, logging to stderr\n", g_name);
    return -1;
#else
    g_stderr = 1;
    return 0;
#endif
}

static const char *level_name(int level)
{
    switch (level) {
    case LF_LOG_ERROR: return "ERROR";
    case LF_LOG_WARNING: return "WARN";
    case LF_LOG_INFO: return "INFO";
    default: return "DEBUG";
    }
}

void lf_log(int level, const char *fmt, ...)
{
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
#ifdef __QNX__
    if (g_slog2_ok) slog2c(g_buf, 0, (uint8_t)level, msg);
#endif
    if (g_stderr) fprintf(stderr, "%s %s: %s\n", g_name, level_name(level), msg);
}
