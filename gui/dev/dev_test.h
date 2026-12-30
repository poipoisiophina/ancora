// dev_test.h
// Part of ancora_dev.cpp: the self test.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

int g_checks = 0, g_fails = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fails;
}

#include "test_config.h"
#include "test_tune.h"
#include "test_window.h"
#include "test_update.h"
#include "test_lang.h"
#include "test_steamvr.h"

// exit code 0 = every check passed. In this order: some leave state the next ones use
int selftest() {
    setvbuf(stdout, nullptr, _IONBF, 0);   // every line reaches the log, also before a crash
    g_sys.mouse_map = L"Local\\ancora_mouse_selftest";   // never the stick of a SteamVR that runs
    g_sys.mouse_event = L"Local\\ancora_mouse_selftest_changed";
    for (void (*test)() : {test_config, test_locked_file, test_tune_math, test_tune_worn, test_tune_let_go, test_tune_edge, test_profiles, test_text_field, test_window,
                           test_tune_run, test_redraw, test_update, test_update_flow, test_lang, test_steamvr, test_staged})
        test();
    std::printf("%d test(s), %d failure(s)\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
