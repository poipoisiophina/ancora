// test_lang.h
// Part of ancora_dev.cpp: self test of the language files.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// languages: every shipped file parses, has every key and no others, and keeps
// the English placeholders; English itself is complete
void test_lang() {
    g.langs = lang_list();
    check(g.langs.size() >= 2, "language files are embedded");
    g.en = load_lang(L"en");
    check(g.en.error.empty() && g.en.missing() == 0 && g.en.unknown.empty(), "English has every string");
    auto u8 = [](const std::wstring& w) {
        std::string u(WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), u.data(), (int)u.size(), nullptr, nullptr);
        return u;
    };
    for (auto& li : g.langs) {
        Lang l = load_lang(li.code);
        std::string code = u8(li.code), why;
        if (!l.error.empty()) why += " error: " + u8(l.error);
        for (int k = 0; k < S_COUNT; ++k) {
            if (l.s[k].empty()) why += std::string(" missing ") + kStrKey[k];
            else if (lang_placeholders(l.s[k]) != lang_placeholders(g.en.s[k]))
                why += std::string(" placeholders ") + kStrKey[k];
        }
        for (auto& x : l.unknown) why += " unknown " + u8(x);
        for (const RuleExample& e : kRuleExamples)   // a new rule gets its example's text as its name
            if (!ancfg::profile_name_ok(u8(l.s[e.name]))) why += std::string(" no rule name ") + kStrKey[e.name];
        std::string what = "language " + code + " (" + u8(li.name) + (li.rtl ? ", rtl" : "") + ") complete" + why;
        check(why.empty(), what.c_str());
    }
    std::vector<LangInfo> fake(5);
    const wchar_t* codes[5] = {L"en", L"pt-BR", L"zh-Hans", L"zh-Hant", L"he"};
    for (int k = 0; k < 5; ++k) fake[k].code = codes[k];
    check(lang_match(fake, L"pt-PT") == L"pt-BR", "Windows pt-PT picks pt-BR when there is no pt-PT");
    {
        std::vector<LangInfo> pt(2);
        pt[0].code = L"pt-BR"; pt[1].code = L"pt-PT";
        check(lang_match(pt, L"pt-PT") == L"pt-PT" && lang_match(pt, L"pt-BR") == L"pt-BR" && lang_match(pt, L"pt-AO") != L"",
              "Windows pt-PT picks pt-PT, pt-BR picks pt-BR, other Portuguese picks one of them");
    }
    check(lang_match(fake, L"zh-CN") == L"zh-Hans" && lang_match(fake, L"zh-TW") == L"zh-Hant" &&
          lang_match(fake, L"zh-HK") == L"zh-Hant" && lang_match(fake, L"zh-Hans-SG") == L"zh-Hans",
          "Windows Chinese variants pick simplified or traditional");
    check(lang_match(fake, L"he-IL") == L"he" && lang_match(fake, L"xx-YY").empty(), "region tags fall back to the language");
    check(lang_resolve(fake, L"he") == L"he" && lang_resolve(fake, L"qps-plocm") == L"qps-plocm", "explicit setting wins");
    g.rtl = false;
    check(sub(L"{n} of {total}, {n}", {{L"n", L"2"}, {L"total", L"6"}}) == L"2 of 6, 2", "placeholders fill every use");
    g.rtl = true;
    std::wstring isod = sub(L"x {v}", {{L"v", L"0.45"}});
    check(isod == std::wstring(L"x \x200f\x202a") + L"0.45" + L"\x202c", "rtl embeds filled values");
    g.rtl = false;
    Lang ps;
    lang_pseudo(ps, g.en, true);
    check(ps.info.rtl && ps.missing() == 0 && lang_placeholders(ps.s[S_step_flick_push]) ==
          lang_placeholders(g.en.s[S_step_flick_push]), "pseudo mirrored language keeps placeholders");
    std::string bad = "<?xml version=\"1.0\"?><!DOCTYPE x [<!ENTITY a \"aaaa\">]><language code=\"x\"><nav_tune>&a;</nav_tune></language>";
    LangInfo bi;
    Lang bl;
    check(!lang_parse(bad, bi, &bl), "a language file with a DTD is refused");
}
