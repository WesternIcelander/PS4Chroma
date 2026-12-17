#include "settings.h"

#include <stdio.h>
#include <string.h>

#include <orbis/libkernel.h>

#include "log.h"

#define SETTINGS_DIR  "/data/beatsaber/chroma"
#define SETTINGS_PATH SETTINGS_DIR "/settings.ini"
#define SETTINGS_TMP  SETTINGS_PATH ".tmp"

#define O_WRONLY_ 0x0001
#define O_CREAT_  0x0200
#define O_TRUNC_  0x0400

ChSettings g_settings;
static ChSettings g_level;

// Keys as PC Chroma's Config properties.
typedef struct {
    const char *key;
    int *value;
} Key;

static const Key k_keys[] = {
    {"ChromaEventsDisabled", &g_settings.chroma_events_disabled},
    {"NoteColoringDisabled", &g_settings.note_coloring_disabled},
    {"ForceZenWallsEnabled", &g_settings.force_zen_walls_enabled},
};
#define N_KEYS (sizeof(k_keys) / sizeof(k_keys[0]))

// Lines of the file that aren't ours (other keys, comments a person added), written back as they were.
static char g_other[2048];
static size_t g_other_len;

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        s[--n] = 0;
    return s;
}

static int parse_bool(const char *v, int *out)
{
    if (!strcmp(v, "true") || !strcmp(v, "True") || !strcmp(v, "1") || !strcmp(v, "on")) {
        *out = 1;
        return 1;
    }
    if (!strcmp(v, "false") || !strcmp(v, "False") || !strcmp(v, "0") || !strcmp(v, "off")) {
        *out = 0;
        return 1;
    }
    return 0;
}

static void keep_line(const char *line)
{
    size_t n = strlen(line);
    if (g_other_len + n + 2 > sizeof(g_other))
        return;
    memcpy(g_other + g_other_len, line, n);
    g_other_len += n;
    g_other[g_other_len++] = '\n';
    g_other[g_other_len] = 0;
}

void settings_load(void)
{
    memset(&g_settings, 0, sizeof(g_settings));
    g_other_len = 0;
    g_other[0] = 0;
    char buf[4096];
    int fd = sceKernelOpen(SETTINGS_PATH, 0 /* O_RDONLY */, 0);
    if (fd < 0) {
        LOG("settings: no %s: defaults (all off)", SETTINGS_PATH);
        g_level = g_settings;
        return;
    }
    int64_t got = 0, n;
    while (got < (int64_t)sizeof(buf) - 1 && (n = sceKernelRead(fd, buf + got, sizeof(buf) - 1 - got)) > 0)
        got += n;
    sceKernelClose(fd);
    buf[got] = 0;
    for (char *line = buf, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        char *s = trim(line);
        char *eq = strchr(s, '=');
        int used = 0;
        if (*s && *s != ';' && *s != '#' && *s != '[' && eq) {
            *eq = 0;
            char *key = trim(s), *value = trim(eq + 1);
            for (size_t i = 0; i < N_KEYS; i++)
                if (!strcmp(key, k_keys[i].key)) {
                    if (!parse_bool(value, k_keys[i].value))
                        LOG("settings: %s = \"%s\" isn't true or false: off", key, value);
                    used = 1;
                }
            if (!used) {
                LOG("settings: unknown key %s (kept)", key);
                *eq = '=';
            }
        }
        // Our header and comment are written anew; everything else is kept.
        if (!used && *s && *s != ';' && strcmp(s, "[Chroma]"))
            keep_line(s);
    }
    g_level = g_settings;
    LOG("settings: Disable Chroma Events %d, Disable Note Coloring %d, Force Zen Mode Walls %d",
        g_settings.chroma_events_disabled, g_settings.note_coloring_disabled, g_settings.force_zen_walls_enabled);
}

int settings_save(void)
{
    char buf[4096];
    size_t n = (size_t)snprintf(buf, sizeof(buf),
                                "; Chroma settings (as PC Chroma's), true or false. A change applies from the next "
                                "level started.\n[Chroma]\n");
    for (size_t i = 0; i < N_KEYS && n < sizeof(buf); i++)
        n += (size_t)snprintf(buf + n, sizeof(buf) - n, "%s = %s\n", k_keys[i].key, *k_keys[i].value ? "true" : "false");
    if (n < sizeof(buf))
        n += (size_t)snprintf(buf + n, sizeof(buf) - n, "%s", g_other);
    if (n >= sizeof(buf))
        n = sizeof(buf) - 1;
    sceKernelMkdir("/data/beatsaber", 0777);
    sceKernelMkdir(SETTINGS_DIR, 0777);
    int fd = sceKernelOpen(SETTINGS_TMP, O_WRONLY_ | O_CREAT_ | O_TRUNC_, 0666);
    if (fd < 0) {
        LOG("settings: can't write %s: 0x%x", SETTINGS_TMP, fd);
        return -1;
    }
    int64_t w = sceKernelWrite(fd, buf, n);
    sceKernelClose(fd);
    if (w != (int64_t)n) {
        LOG("settings: writing %s failed (%ld of %zu bytes)", SETTINGS_TMP, (long)w, n);
        return -1;
    }
    int rc = sceKernelRename(SETTINGS_TMP, SETTINGS_PATH);
    if (rc < 0) {
        LOG("settings: rename to %s failed: 0x%x", SETTINGS_PATH, rc);
        return -1;
    }
    LOG("settings: saved: Disable Chroma Events %d, Disable Note Coloring %d, Force Zen Mode Walls %d",
        g_settings.chroma_events_disabled, g_settings.note_coloring_disabled, g_settings.force_zen_walls_enabled);
    return 0;
}

const ChSettings *settings_level(void) { return &g_level; }

void settings_level_start(void) { g_level = g_settings; }
