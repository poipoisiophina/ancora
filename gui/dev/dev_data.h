// dev_data.h
// Part of ancora_dev.cpp: made up stick values and releases.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// %TEMP%\, where the tests and the demo keep their files
std::wstring temp_dir() {
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    return tmp;
}

// both sticks as a driver would publish them at time now: the left one drifts, the right
// one is held off center and circles
void fake_state(uint64_t now) {
    AncoraState& s = g_live.snap;
    s.magic = ANCORA_STATE_MAGIC; s.version = ANCORA_STATE_VERSION;
    s.tick_ms = now; s.enable = 1; s.generation = 3;
    float t = (now % 100000) / 1000.0f;
    AncoraHandState& l = s.hand[0];
    l.enable = 1; l.touch_gate = 1; l.deadzone = 0.0f;
    l.raw_x = 0.16f + 0.04f * std::sin(t * 1.7f); l.raw_y = 0.38f + 0.05f * std::cos(t * 1.3f);
    l.out_x = 0; l.out_y = 0; l.touch = 0; l.tracked = 7; l.gated = 1; l.updates = (uint32_t)(t * 500);
    strcpy_s(l.model, "Oculus Quest3 (Left Controller)");
    l.last_update_ms = now;
    l.rest_count = 16; l.rest_x = 0.15f; l.rest_y = 0.33f; l.rest_spread = 0.21f;   // rests scattered
    AncoraHandState& r = s.hand[1];
    r.enable = 1; r.touch_gate = 0; r.deadzone = 0.20f; r.average_ms = 100;
    r.raw_x = 0.62f * std::cos(t * 0.4f + 0.9f); r.raw_y = 0.62f * std::sin(t * 0.4f + 0.9f);
    r.out_x = r.raw_x * 0.775f; r.out_y = r.raw_y * 0.775f;   // (0.62 - 0.20) / 0.80 / 0.62
    r.touch = 1; r.tracked = 7; r.gated = 0; r.updates = (uint32_t)(t * 500);
    strcpy_s(r.model, "Oculus Quest3 (Right Controller)");
    r.last_update_ms = now;
    r.rest_count = 20; r.rest_moved = 1; r.rest_x = 0.30f; r.rest_y = -0.13f;   // settled away from its center
    g_live.valid = true;
}

// a release list as the GitHub API sends it
const char* const kFakeReleases = R"json([
 {"tag_name":"v0.2.7","name":"ancora 0.2.7","draft":false,"prerelease":true,"published_at":"2026-12-02T10:00:00Z",
  "html_url":"https://github.com/poipoisiophina/ancora/releases/tag/v0.2.7",
  "body":"### New features\n- An update window: the panel looks for a new release once a day and shows its notes\n- Skip a version you do not want, or download the setup only\n\n### Improvements\n* The thumb gate fallback ends off the rim and on a frozen stick\n* Tune buttons wrap when a language needs more room\n\n### Fixes\n- The tray icon comes back after Explorer restarts by @someone in https://github.com/poipoisiophina/ancora/pull/7\n\n**Full Changelog**: https://github.com/poipoisiophina/ancora/compare/v0.2.6...v0.2.7",
  "assets":[{"name":"ancora-setup-0.2.7.exe","size":3712345,"digest":"sha256:200026d6ec76e37c535fef29e62ed1b16d848ca5c357f966522e9660be4ad7d1",
             "browser_download_url":"https://github.com/poipoisiophina/ancora/releases/download/v0.2.7/ancora-setup-0.2.7.exe"},
            {"name":"panel-screenshots.zip","size":583747,"browser_download_url":"https://github.com/poipoisiophina/ancora/releases/download/v0.2.7/panel-screenshots.zip"}]},
 {"tag_name":"v0.3.0-draft","draft":true,"prerelease":false,"published_at":null,"body":"","assets":[]},
 {"tag_name":"v0.2.6","draft":false,"prerelease":true,"published_at":"2026-11-29T13:16:02Z","html_url":"https://github.com/poipoisiophina/ancora/releases/tag/v0.2.6",
  "body":"**Full Changelog**: https://github.com/poipoisiophina/ancora/compare/v0.2.5...v0.2.6",
  "assets":[{"name":"ancora-setup-0.2.6.exe","size":3633843,"browser_download_url":"https://example.com/ancora-setup-0.2.6.exe"}]},
 {"tag_name":"v0.2.3","draft":false,"prerelease":true,"published_at":"2026-11-19T15:47:57Z","html_url":"https://github.com/poipoisiophina/ancora/releases/tag/v0.2.3",
  "body":"## What's Changed\n* ancora: bump the actions group with 4 updates by @dependabot[bot] in https://github.com/poipoisiophina/ancora/pull/1\n\n## New Contributors\n* @dependabot[bot] made their first contribution in https://github.com/poipoisiophina/ancora/pull/1\n\n**Full Changelog**: https://github.com/poipoisiophina/ancora/compare/v0.2.2...v0.2.3","assets":[]},
 {"tag_name":"v0.1.9","draft":false,"prerelease":true,"published_at":"2026-11-02T09:12:00Z","body":"Centering, a direction-shaped deadzone and the response curve.","assets":[]},
 {"tag_name":"nightly","draft":false,"prerelease":true,"published_at":"2026-11-01T00:00:00Z","body":"","assets":[]}
])json";
