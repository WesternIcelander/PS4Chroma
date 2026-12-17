// Host test for src/chroma_read.c: reads each beatmap file listed on stdin (paths relative to argv[1]) and prints the
// same dump as `node tools/chroma-dump.js dump` (or `full` with -f). See run.sh. -t prints the reading time per file.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "chroma_read.h"

static const char *const k_kinds[CH_KINDS + 1] = {"note", "bomb", "wall", "arc", "chain", "event"};

static uint32_t bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static uint64_t fnv_add(uint64_t h, const char *s)
{
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 0x100000001b3ull;
    }
    return h;
}
#define FNV_START 0xcbf29ce484222325ull

// One record line is built in g_rec, then printed (full) or added to its kind's hash.
static char g_rec[65536];
static size_t g_len;
static int g_full;
static uint64_t g_hash[CH_KINDS + 1];
static int g_count[CH_KINDS + 1];

static void out(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(g_rec + g_len, sizeof(g_rec) - g_len, fmt, ap);
    va_end(ap);
    if (n > 0)
        g_len += (size_t)n < sizeof(g_rec) - g_len ? (size_t)n : sizeof(g_rec) - g_len - 1;
}

static void end_record(int kind)
{
    if (g_full) {
        printf("%s\n", g_rec);
    } else {
        g_hash[kind] = fnv_add(fnv_add(g_hash[kind], g_rec), "\n");
    }
    g_count[kind]++;
    g_len = 0;
    g_rec[0] = 0;
}

static void out_color(const char *tag, ChColor c)
{
    out("%s%08x,%08x,%08x,%08x", tag, bits(c.r), bits(c.g), bits(c.b), bits(c.a));
}

// JSON.stringify of a UTF-8 string.
static void out_json_string(const char *s)
{
    out("\"");
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        switch (ch) {
        case '"': out("\\\""); break;
        case '\\': out("\\\\"); break;
        case '\b': out("\\b"); break;
        case '\f': out("\\f"); break;
        case '\n': out("\\n"); break;
        case '\r': out("\\r"); break;
        case '\t': out("\\t"); break;
        default:
            if (ch < 0x20)
                out("\\u%04x", ch);
            else
                out("%c", ch);
        }
    }
    out("\"");
}

static void out_ids(const ChMap *m, int off, int n)
{
    for (int i = 0; i < n; i++)
        out("%s%d", i ? "," : "", m->ids[off + i]);
}

static void dump(const char *rel, const ChMap *m)
{
    char line[256];
    printf("FILE %s v%d.%d\n", rel, m->version_major, m->version_minor);
    printf("COUNTS");
    for (int k = 0; k < CH_KINDS; k++)
        printf(" %d", m->n_obj[k]);
    printf(" %d %d %d %d\n", m->n_events, m->dropped_notes, m->errors, m->legacy);
    for (int k = 0; k < CH_KINDS; k++) {
        uint64_t h = FNV_START;
        for (int i = 0; i < m->n_obj[k]; i++) {
            const ChObject *o = &m->obj[k][i];
            snprintf(line, sizeof(line), "%08x %08x %d %d %d %d %d %d\n", bits(o->beat), bits(o->beat2), o->x, o->y,
                     o->c, o->d, o->tx, o->ty);
            h = fnv_add(h, line);
        }
        printf("HASH %s %016llx\n", k_kinds[k], (unsigned long long)h);
    }
    uint64_t h = FNV_START;
    for (int i = 0; i < m->n_events; i++) {
        const ChEvent *e = &m->events[i];
        snprintf(line, sizeof(line), "%08x %d %d %08x\n", bits(e->beat), e->type, e->value, bits(e->fvalue));
        h = fnv_add(h, line);
    }
    printf("HASH event %016llx\n", (unsigned long long)h);

    for (int k = 0; k <= CH_KINDS; k++)
        g_hash[k] = FNV_START, g_count[k] = 0;
    g_len = 0;
    g_rec[0] = 0;

    for (int k = 0; k < CH_KINDS; k++)
        for (int i = 0; i < m->n_obj[k]; i++) {
            const ChObject *o = &m->obj[k][i];
            if (o->data == CH_DATA_NONE)
                continue;
            out("O %s %d", k_kinds[k], i);
            if (o->data == CH_DATA_ERROR) {
                out(" ERR");
            } else {
                const ChObjectData *d = &m->odata[o->data];
                if (d->has_color)
                    out_color(" c=", d->color);
                if (d->spawn_effect >= 0)
                    out(" s=%d", d->spawn_effect);
                if (d->disable_debris >= 0)
                    out(" d=%d", d->disable_debris);
            }
            end_record(k);
        }

    for (int i = 0; i < m->n_events; i++) {
        const ChEvent *e = &m->events[i];
        if (e->data == CH_DATA_NONE)
            continue;
        out("E %d", i);
        if (e->data == CH_DATA_ERROR) {
            out(" ERR");
            end_record(CH_KINDS);
            continue;
        }
        const ChEventData *d = &m->edata[e->data];
        if (d->has & CH_E_COLOR)
            out_color((d->has & CH_E_LEGACY) ? " L=" : " c=", d->color);
        if (d->has & CH_E_LIGHTID) {
            out(" id=");
            out_ids(m, d->lightid_off, d->lightid_n);
        }
        if (d->has & CH_E_PROPID) {
            out(" pid%s%s=", d->propid_list ? "l" : "s", d->propid_bad ? "!" : "");
            out_ids(m, d->propid_off, d->propid_n);
        }
        if (d->has & CH_E_EASING)
            out(" ease=%d", d->easing);
        if (d->has & CH_E_LERP)
            out(" lerp=%d", d->lerp);
        if (d->lock_position)
            out(" lock");
        if (d->has & CH_E_NAME) {
            out(" name=");
            out_json_string(m->strings + d->name_off);
        }
        if (d->has & CH_E_DIRECTION)
            out(" dir=%d", d->direction);
        if (d->has & CH_E_COUNTER_SPIN)
            out(" cs=%d", d->counter_spin);
        if (d->has & CH_E_RESET)
            out(" reset=%d", d->reset);
        if (d->has & CH_E_STEP)
            out(" step=%08x", bits(d->step));
        if (d->has & CH_E_PROP)
            out(" prop=%08x", bits(d->prop));
        if (d->has & CH_E_SPEED)
            out(" speed=%08x", bits(d->speed));
        if (d->has & CH_E_ROTATION)
            out(" rot=%08x", bits(d->rotation));
        if (d->step_mult != 1)
            out(" sm=%08x", bits(d->step_mult));
        if (d->prop_mult != 1)
            out(" pm=%08x", bits(d->prop_mult));
        if (d->speed_mult != 1)
            out(" spm=%08x", bits(d->speed_mult));
        if (d->has & CH_E_GRADIENT) {
            out(" g=%08x,", bits(d->grad_duration));
            out_color("", d->grad_start);
            out_color(",", d->grad_end);
            out(",%d", d->grad_easing);
        }
        end_record(CH_KINDS);
    }
    if (!g_full)
        for (int k = 0; k <= CH_KINDS; k++)
            printf("DATA %s %d %016llx\n", k_kinds[k], g_count[k], (unsigned long long)g_hash[k]);
}

static int read_file(const char *path, char **data, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    *data = malloc((size_t)size + 1);
    if (!*data || fread(*data, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        return -1;
    }
    fclose(f);
    (*data)[size] = 0;
    *len = (size_t)size;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: chroma_test <CustomLevels dir> [-t | -f] < list\n");
        return 2;
    }
    int timing = argc > 2 && !strcmp(argv[2], "-t");
    g_full = argc > 2 && !strcmp(argv[2], "-f");
    char rel[2048], path[4096];
    while (fgets(rel, sizeof(rel), stdin)) {
        rel[strcspn(rel, "\r\n")] = 0;
        if (!rel[0])
            continue;
        snprintf(path, sizeof(path), "%s/%s", argv[1], rel);
        char *text;
        size_t len;
        if (read_file(path, &text, &len)) {
            printf("FILE %s ERROR\n", rel);
            continue;
        }
        ChMap m;
        char err[128];
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        int rc = chroma_read(text, len, &m, err, sizeof(err));
        clock_gettime(CLOCK_MONOTONIC, &t1);
        if (timing)
            printf("%8.2f ms %9zu bytes %s\n", (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6, len,
                   rel);
        else if (rc)
            printf("FILE %s ERROR\n", rel);
        else
            dump(rel, &m);
        chroma_free(&m);
        free(text);
    }
    return 0;
}
