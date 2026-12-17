// Chroma: colors from custom maps' customData (notes, bombs, arcs, chains, walls, lights) for Beat Saber on PS4,
// as Chroma does on PC (GoldHEN plugin). Maps come from CustomMaps; without it Chroma loads, logs and stays idle.
// Works with or without the FPFC plugin.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <GoldHEN.h>
#include <orbis/libkernel.h>

#include "bridge/il2cpp_bridge.h"
#include "custommaps_link.h"
#include "game.h"
#include "level.h"
#include "match.h"
#include "notes.h"
#include "sabers.h"
#include "walls.h"
#include "lightids.h"
#include "lights.h"
#include "rings.h"
#include "settings.h"
#include "settings_ui.h"
#include "log.h"

#define attr_public __attribute__((visibility("default")))
// GoldHEN calls the plugin entry points with a misaligned stack; realign so -O2 SSE stores do not fault.
#define attr_entry __attribute__((force_align_arg_pointer))
#define attr_module_hidden __attribute__((weak)) __attribute__((visibility("hidden")))

attr_public const char *g_pluginName = "chroma";
attr_public const char *g_pluginDesc = "Chroma colors for custom maps in Beat Saber (CUSA12878)";
attr_public const char *g_pluginAuth = "Siggi";
attr_public uint32_t g_pluginVersion = CH_VERSION;

#define GAME_TITLE_ID "CUSA12878"

static volatile int g_hooks_failed = -1;

// Runs on the game's main thread right after il2cpp_init returns, before any managed code.
static void on_runtime_ready(void)
{
    g_hooks_failed = level_install_hooks() + match_install_hooks() + notes_install_hooks() +
                     sabers_install_hooks() + walls_install_hooks() +
                     lightids_install_hooks() + lights_install_hooks() + rings_install_hooks() +
                     settings_ui_install_hooks();
}

// Name lookup vs the offline dump, for every game method in the hook set.
static int check_game_methods(void)
{
    int bad = 0;
    for (size_t i = 0; i < sizeof(k_game_methods) / sizeof(k_game_methods[0]); i++) {
        const GameMethod *g = &k_game_methods[i];
        const MethodInfo *m = bridge_find_method(NULL, g->ns, g->klass, g->method, g->argc);
        uint32_t rva = m ? (uint32_t)bridge_rva((uintptr_t)m->methodPointer) : 0;
        const char *verdict = "MATCH";
        if (!m) {
            verdict = "NOT FOUND";
            bad++;
        } else if (rva != g->rva_204) {
            // Overloads with the same argument count: fall back to the dump address.
            const MethodInfo *alt = bridge_find_method_rva(NULL, g->ns, g->klass, g->rva_204);
            verdict = alt ? "MATCH (other overload)" : "MISMATCH";
            if (!alt)
                bad++;
        }
        LOG("  %s%s%s::%s/%d rva 0x%x dump 0x%x -> %s", g->ns, g->ns[0] ? "." : "", g->klass, g->method, g->argc, rva,
            g->rva_204, verdict);
    }
    return bad;
}

static void *attr_entry main_thread(void *arg)
{
    if (!bridge_start(120 * 1000, on_runtime_ready))
        goto out;
    if (!bridge_wait_ready(120 * 1000))
        goto out;
    il2cpp.thread_attach(il2cpp.domain_get());

    LOG("game method lookups:");
    int bad = check_game_methods();
    LOG("game method lookups: %d bad, hooks: %d failed", bad, g_hooks_failed);

    // CustomMaps is loaded by the time the runtime is ready (GoldHEN loads every plugin before the game runs),
    // but the wait costs nothing and covers a slow start.
    settings_load();
    int linked = custommaps_link_start(30 * 1000);
    if (custommaps_linked())
        settings_ui_start();

    if (bad || g_hooks_failed)
        notify("Chroma: problems (see chroma.log)");
    else if (!linked)
        notify("Chroma: CustomMaps not found, idle");
    else
        notify("Chroma: ready");

out:
    LOG("main thread done");
    scePthreadExit(NULL);
    return NULL;
}

int32_t attr_public attr_entry plugin_load(int32_t argc, const char *argv[])
{
    struct proc_info info;
    memset(&info, 0, sizeof(info));
    int have_info = sys_sdk_proc_info(&info) == 0;
    // Only touch the log file inside the game, so other titles never truncate it.
    if (!have_info || strcmp(info.titleid, GAME_TITLE_ID) == 0)
        log_open();
    if (have_info) {
        LOG("loaded v%x (%s) into %s %s pid=%d", CH_VERSION, CH_GIT_REV, info.titleid, info.version, info.pid);
        if (strcmp(info.titleid, GAME_TITLE_ID) != 0) {
            LOG("not %s, staying idle", GAME_TITLE_ID);
            return 0;
        }
    } else {
        LOG("loaded v%x (%s), sys_sdk_proc_info failed", CH_VERSION, CH_GIT_REV);
    }

    OrbisPthread thread;
    int rc = scePthreadCreate(&thread, NULL, main_thread, NULL, "chroma_main");
    if (rc != 0)
        LOG("scePthreadCreate failed: 0x%x", rc);
    return 0;
}

int32_t attr_public attr_entry plugin_unload(int32_t argc, const char *argv[])
{
    LOG("unloaded");
    return 0;
}

int32_t attr_module_hidden module_start(int64_t argc, const void *args) { return 0; }
int32_t attr_module_hidden module_stop(int64_t argc, const void *args) { return 0; }
