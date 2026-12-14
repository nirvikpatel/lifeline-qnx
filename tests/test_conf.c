/* Config parser tests. Run from the deploy folder so config/lifeline.conf is the shipped file. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lf_conf.h"
#include "lf_test.h"

static char g_text[65536];
static char g_err[256];

static int load_text(void)
{
    FILE *f = fopen("config/lifeline.conf", "rb");
    if (!f) return -1;
    size_t n = fread(g_text, 1, sizeof g_text - 1, f);
    fclose(f);
    g_text[n] = '\0';
    return 0;
}

/* The shipped text with the line for `key` replaced by `line` (NULL removes it). */
static const char *with_line(const char *key, const char *line)
{
    static char out[65536];
    out[0] = '\0';
    const char *p = g_text;
    size_t klen = strlen(key);
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p + 1) : strlen(p);
        int match = strncmp(p, key, klen) == 0 && (p[klen] == ' ' || p[klen] == '=');
        if (!match) strncat(out, p, len);
        else if (line) {
            strcat(out, line);
            strcat(out, "\n");
        }
        p += len;
    }
    return out;
}

static int parse(const char *text)
{
    struct lf_conf c;
    return lf_conf_parse(text, &c, g_err, sizeof g_err);
}

static void test_shipped_file(void)
{
    struct lf_conf c;
    int r = lf_conf_load("config/lifeline.conf", &c, g_err, sizeof g_err);
    if (r) fprintf(stderr, "  %s\n", g_err);
    CHECK_INT(r, 0);
    CHECK_INT(c.long_distraction_ms, 3000);
    CHECK_INT(c.glance_tolerance_ms, 100);
    CHECK_INT(c.distinct_warning_phase_ms, 3000);
    CHECK_INT(c.camera_port, 5600);
    CHECK_NEAR(c.face_conf_min, 0.6, 1e-6);
    CHECK(strcmp(c.psap_host, "192.168.212.1") == 0);
}

static void test_missing_file(void)
{
    struct lf_conf c;
    CHECK_INT(lf_conf_load("config/does-not-exist.conf", &c, g_err, sizeof g_err), -1);
    CHECK_STR_HAS(g_err, "does-not-exist");
}

static void test_out_of_range(void)
{
    CHECK_INT(parse(with_line("distinct_warning_phase_ms", "distinct_warning_phase_ms = 5001")), -1);
    CHECK_STR_HAS(g_err, "distinct_warning_phase_ms");
    CHECK_STR_HAS(g_err, "out of range");
    CHECK_INT(parse(with_line("glance_tolerance_ms", "glance_tolerance_ms = 40")), -1); /* ADDW >= 50 ms */
    CHECK_INT(parse(with_line("face_conf_min", "face_conf_min = 1.5")), -1);
    CHECK_INT(parse(with_line("camera_port", "camera_port = 0")), -1);
}

static void test_bad_syntax(void)
{
    CHECK_INT(parse(with_line("long_distraction_ms", "long_distraction_ms = 3000ms")), -1);
    CHECK_STR_HAS(g_err, "not an integer");
    CHECK_INT(parse(with_line("long_distraction_ms", "long_distraction_ms 3000")), -1);
    CHECK_STR_HAS(g_err, "key = value");
    CHECK_INT(parse(with_line("long_distraction_ms", "long_distraction_ms =")), -1);
    CHECK_INT(parse(with_line("psap_host", "psap_host = 192.168.0.300")), -1);
    CHECK_INT(parse(with_line("psap_host", "psap_host = example.com")), -1);
}

static void test_unknown_missing_duplicate(void)
{
    char buf[70000];
    snprintf(buf, sizeof buf, "%sbogus_key = 1\n", g_text);
    CHECK_INT(parse(buf), -1);
    CHECK_STR_HAS(g_err, "unknown key 'bogus_key'");

    CHECK_INT(parse(with_line("sleep_ms", NULL)), -1);
    CHECK_STR_HAS(g_err, "missing key 'sleep_ms'");

    snprintf(buf, sizeof buf, "%ssleep_ms = 3000\n", g_text);
    CHECK_INT(parse(buf), -1);
    CHECK_STR_HAS(g_err, "given twice");
}

static void test_cross_checks(void)
{
    CHECK_INT(parse(with_line("microsleep_ms", "microsleep_ms = 3000")), -1); /* equal to sleep_ms */
    CHECK_STR_HAS(g_err, "microsleep_ms");
    CHECK_INT(parse(with_line("distinct_warning_phase_max_ms", "distinct_warning_phase_max_ms = 2000")), -1);
    CHECK_STR_HAS(g_err, "exceeds");
    CHECK_INT(parse(with_line("vats_cumulative_ms", "vats_cumulative_ms = 30000")), -1);
}

static void test_comments_and_spacing(void)
{
    /* Tabs, no spaces around '=', trailing comment and CRLF line endings are accepted. */
    CHECK_INT(parse(with_line("sleep_ms", "\tsleep_ms=3500\t# changed\r")), 0);
}

int main(void)
{
    if (load_text() != 0) {
        fprintf(stderr, "cannot read config/lifeline.conf (run from the deploy folder)\n");
        return 2;
    }
    RUN(test_shipped_file);
    RUN(test_missing_file);
    RUN(test_out_of_range);
    RUN(test_bad_syntax);
    RUN(test_unknown_missing_duplicate);
    RUN(test_cross_checks);
    RUN(test_comments_and_spacing);
    TEST_DONE("test_conf");
}
