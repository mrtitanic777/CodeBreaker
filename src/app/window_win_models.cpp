// app/window_win_models.cpp -- the Tools and Settings pages' models, and the choosers the window uses: what a page shows, made from the tools and the settings.
// cb-unity: alone
#ifdef _WIN32
#include "app/window_win_app.hpp"

namespace cb::app::window::native {

// The Language list of the window from what the translator says it can write.
std::vector<LanguageItem> ww_items(const std::vector<translate::capability::Target>& targets) {
    std::vector<LanguageItem> items;
    for (const translate::capability::Target& t : targets) items.push_back({t.id, t.name, t.supported, t.reason});
    return items;
}

// The index of the language `id` in `items`; the first supported one when it is not there.
int ww_index_of(const std::vector<LanguageItem>& items, const std::string& id) {
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].id == id) return static_cast<int>(i);
    return 0;
}

// The list as shown: every group that has a tool matching the search, its heading, then the tools (their indexes in tools::all()).
void ww_fill_tool_rows(Model& m) {
    m.tool_rows.clear();
    const std::vector<const tools::Tool*> found = tools::search(m.tool_query, m.developer_tools);
    for (const std::string& group : tools::groups()) {
        bool heading = false;
        for (const tools::Tool* t : found) {
            if (t->group != group) continue;
            if (!heading) {
                m.tool_rows.push_back({true, group, -1});
                heading = true;
            }
            m.tool_rows.push_back({false, t->title, ww_tool_index(t)});
        }
    }
    m.tools_count_text = "Search tools";
}

// The selected tool's title, sentence and form, with the values entered so far.
void ww_load_tool(Model& m, int tool, const tools::Values& values) {
    m.tool_selected = tool;
    m.tool_fields.clear();
    if (tool < 0) return;
    const tools::Tool& t = tools::all()[static_cast<std::size_t>(tool)];
    m.tool_title = t.title;
    m.tool_description = t.description;
    for (std::size_t i = 0; i < t.inputs.size(); ++i) {
        const tools::Input& in = t.inputs[i];
        FieldItem f;
        f.label = in.label;
        f.text = i < values.inputs.size() ? values.inputs[i] : std::string();
        f.required = true;
        if (in.kind == tools::InputKind::Module) {
            f.kind = 6;
            f.hint = "Type to search the work folder's modules";
        } else {
            f.kind = 5;
            f.accept = in.kind == tools::InputKind::Folder ? 1 : in.kind == tools::InputKind::Either ? 2 : 0;
            f.hint = in.accepts.empty() ? std::string(f.accept == 1 ? "or Browse for one" : "or Browse for one") : in.accepts;
            std::error_code ec;
            if (!f.text.empty() && stdfs::is_directory(fs::from_text(f.text), ec)) f.note = "folder";
        }
        m.tool_fields.push_back(std::move(f));
    }
    m.tool_choice_label = t.choice_label;
    m.tool_choices.clear();
    for (const tools::Choice& c : t.choices) m.tool_choices.push_back(c.label);
    m.tool_choice = std::clamp(values.choice, 0, std::max(0, static_cast<int>(t.choices.size()) - 1));
    m.tool_can_run = !tools::missing(t, values).has_value();
}

namespace {

FieldItem ww_field_of(const settings::Row& r) {
    FieldItem f;
    f.label = r.label.empty() ? r.key : r.label;
    f.note = r.hint;
    f.text = r.value;
    if (r.kind == settings::Kind::Path) {
        f.kind = 0;
        f.hint = r.set ? "Not found" : "Not set";
    } else if (r.kind == settings::Kind::Toggle) {
        f.kind = 4;
        f.text = text::lower(r.value) == "true" ? "1" : "";
    } else {
        f.kind = 2;
        f.hint = "Not set";
    }
    return f;
}

bool ww_matches(const std::string& query, std::initializer_list<std::string_view> texts) {
    const std::string q = text::lower(text::trim(query));
    for (std::string_view t : texts)
        if (text::lower(t).find(q) != std::string::npos) return true;
    return false;
}

ToolTileItem ww_tile_of(const settings::ToolCard& c) {
    ToolTileItem t;
    t.id = c.id;
    t.name = c.name;
    t.folder = c.folder;
    t.download = c.download;
    switch (c.state) {
        case settings::ToolState::BuiltIn:
            t.state = 0;
            t.line = c.description;
            t.foot = "Part of CodeBreaker";
            break;
        case settings::ToolState::Ready:
            t.state = 1;
            t.line = c.location;
            t.foot = c.how + (c.version.empty() ? std::string() : " \xC2\xB7 version " + c.version);
            break;
        case settings::ToolState::NotWorking:
            t.state = 2;
            t.line = c.location;
            t.foot = c.problem.empty() ? std::string("It does not work from there") : c.problem;
            if (!t.foot.empty()) t.foot[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(t.foot[0])));
            break;
        case settings::ToolState::Missing:
            t.state = 3;
            t.line = c.description;
            t.foot = c.needed_for.empty() ? std::string("Optional") : "Needed for " + c.needed_for;
            break;
    }
    return t;
}

// Advanced: its menu, and the chosen group (or what the search finds) from the tool cards and the settings.
void ww_fill_advanced(Model& m, const std::vector<settings::Row>& rows, const std::vector<settings::ToolCard>& cards,
                      const std::vector<config::tools::Tool>& catalog) {
    m.settings_nav.clear();
    m.tool_tiles.clear();
    m.tool_attachable.clear();
    m.settings_pane_empty.clear();
    const auto shown = [](const settings::ToolCard& c) { return !c.developer || c.state != settings::ToolState::Missing; };
    const auto in_group = [](const settings::ToolCard& c, const settings::ToolGroup& g) {
        return std::find(g.roles.begin(), g.roles.end(), c.role) != g.roles.end();
    };
    std::size_t ready = 0, missing = 0;
    for (const settings::ToolCard& c : cards) {
        if (!shown(c)) continue;
        if (c.state == settings::ToolState::BuiltIn || c.state == settings::ToolState::Ready) ++ready;
        else ++missing;
    }
    m.settings_summary = std::to_string(ready) + " tools ready" + (missing == 0 ? std::string() : ", " + std::to_string(missing) + " not found or not working") +
                         ". A change is saved when you make it.";

    // the menu
    static constexpr int kGlyphs[] = {0xE943, 0xE756, 0xE7C3, 0xE90F, 0xE74C};
    m.settings_nav.push_back({true, "TOOLS"});
    const std::vector<settings::ToolGroup>& groups = settings::tool_groups();
    for (std::size_t g = 0; g < groups.size(); ++g) {
        std::size_t count = 0, gone = 0;
        for (const settings::ToolCard& c : cards) {
            if (!in_group(c, groups[g]) || !shown(c)) continue;
            ++count;
            if (c.state == settings::ToolState::Missing || c.state == settings::ToolState::NotWorking) ++gone;
        }
        m.settings_nav.push_back({false, groups[g].label, g < std::size(kGlyphs) ? kGlyphs[g] : 0,
                                  gone > 0 ? std::to_string(gone) + " missing" : std::to_string(count), gone > 0});
    }
    m.settings_nav.push_back({true, "OPTIONS"});
    const int performance = static_cast<int>(m.settings_nav.size());
    m.settings_nav.push_back({false, "Performance", 0xE9D9, "", false});
    const int folders = static_cast<int>(m.settings_nav.size());
    m.settings_nav.push_back({false, "Folders", 0xE8B7, "", false});
    const int developer = static_cast<int>(m.settings_nav.size());
    std::size_t developer_count = 0;
    for (const settings::Row& r : rows)
        if (settings::is_developer_setting(r.key, catalog)) ++developer_count;
    m.settings_nav.push_back({false, "Developer", 0xEC7A, std::to_string(developer_count), false});
    if (m.settings_group < 1 || m.settings_group >= static_cast<int>(m.settings_nav.size()) || m.settings_nav[static_cast<std::size_t>(m.settings_group)].heading)
        m.settings_group = 1;

    const auto add_row = [&](const settings::Row& r) {
        FieldItem f = ww_field_of(r);
        if (r.kind == settings::Kind::Text && !r.set) f.hint = "Automatic";
        if (r.kind == settings::Kind::Path && !r.set) f.hint = "Not set: " + (r.hint.empty() ? std::string("optional") : r.hint);
        m.setting_fields.push_back(std::move(f));
        m.setting_keys.push_back(r.key);
    };
    const auto row_of = [&](const std::string& key) -> std::optional<settings::Row> {
        for (const settings::Row& r : rows)
            if (r.key == key) return r;
        settings::Row r;   // (a limit settings.json does not name yet: empty, the automatic value)
        r.key = key;
        r.value = "";
        r.kind = settings::Kind::Text;
        r.set = false;
        r.label = settings::plain_label(key);
        r.hint = settings::plain_hint(key);
        return r;
    };

    if (!text::trim(m.settings_query).empty()) {   // the search: every tool and setting that matches, whatever its group
        m.settings_pane_title = "Results for \xE2\x80\x9C" + std::string(text::trim(m.settings_query)) + "\xE2\x80\x9D";
        m.settings_pane_note = "Tools and settings whose name or description has it.";
        for (const settings::ToolCard& c : cards)
            if (ww_matches(m.settings_query, {c.name, c.description, c.role, c.id})) (shown(c) ? m.tool_tiles : m.tool_attachable).push_back(ww_tile_of(c));
        for (const settings::Row& r : rows) {
            bool tool_setting = false;
            for (const config::tools::Tool& t : catalog) tool_setting = tool_setting || t.setting == r.key;
            if (settings::is_everyday(r.key) || tool_setting) continue;
            if (ww_matches(m.settings_query, {r.label, r.hint, r.key})) add_row(r);
        }
        if (m.tool_tiles.empty() && m.tool_attachable.empty() && m.setting_fields.empty()) m.settings_pane_empty = "Nothing matches.";
        return;
    }
    const int group = m.settings_group;
    if (group == performance) {
        m.settings_pane_title = "Performance";
        m.settings_pane_note = "How hard CodeBreaker works. Empty means it chooses for this computer.";
        for (const std::string& key : settings::performance_keys()) add_row(*row_of(key));
    } else if (group == folders) {
        m.settings_pane_title = "Folders";
        m.settings_pane_note = "Where CodeBreaker keeps its working files. Not set means its own folder.";
        for (const std::string& key : settings::folder_keys()) add_row(*row_of(key));
    } else if (group == developer) {
        m.settings_pane_title = "Developer";
        m.settings_pane_note = "For working on CodeBreaker itself and the Windows 95 project. Most people never need these.";
        for (const settings::Row& r : rows)
            if (settings::is_developer_setting(r.key, catalog)) add_row(r);
    } else {
        const std::size_t g = static_cast<std::size_t>(group - 1);   // (the groups of tools follow the TOOLS heading)
        if (g < groups.size()) {
            m.settings_pane_title = groups[g].label;
            m.settings_pane_note = "Found on this computer, or attached by you. Only tools that work are used.";
            for (const settings::ToolCard& c : cards) {
                if (!in_group(c, groups[g])) continue;
                (shown(c) ? m.tool_tiles : m.tool_attachable).push_back(ww_tile_of(c));
            }
        }
    }
}

}  // namespace

// The Settings page from the settings: the main view is Theme, the output folder and Keep the computer responsive, and what this computer can
// convert; Advanced (m.settings_advanced) is the tools attached to this computer by group, then Performance, Folders and Developer.
void ww_fill_settings(Model& m, const std::vector<settings::Row>& rows, settings::Theme theme, const std::vector<settings::ToolCard>& cards,
                      const std::vector<config::tools::Tool>& catalog) {
    m.setting_fields.clear();
    m.setting_keys.clear();
    m.capabilities.clear();
    const auto& field_of = ww_field_of;
    if (m.settings_advanced) {
        ww_fill_advanced(m, rows, cards, catalog);
        return;
    }
    m.setting_fields.push_back({"Theme", 3, settings::theme_name(theme), {"System", "Light", "Dark"}, false, "", "Follow Windows, or always light or dark."});
    m.setting_keys.push_back("");
    for (const char* key : {"converted", "low_load"}) {
        for (const settings::Row& r : rows) {
            if (r.key != key) continue;
            FieldItem f = field_of(r);
            if (r.key == "converted") {
                f.label = "Save converted source to";
                f.kind = 1;
            }
            m.setting_fields.push_back(std::move(f));
            m.setting_keys.push_back(r.key);
        }
    }
    m.setting_fields.push_back({"Show developer tools", 4, m.developer_tools ? "1" : "", {}, false, "",
                                "The batch, check and maintenance tools are listed on the Tools page too."});
    m.setting_keys.push_back(std::string(kWwDeveloperKey));
    for (const settings::Capability& c : settings::capabilities(rows)) m.capabilities.push_back({c.label, c.note, c.ready, c.key, c.folder});
}

// A file or folder the person chooses ("" when they cancel).
std::string ww_choose_path(HWND owner, bool folder) {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())))) return {};
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    dialog->SetTitle(folder ? L"Choose a folder" : L"Choose a file");
    if (FAILED(dialog->Show(owner))) return {};
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(item.put()))) return {};
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || path == nullptr) return {};
    const std::string chosen = narrow(path);
    CoTaskMemFree(path);
    return chosen;
}

// A UTF-8 string one character before / after byte `at`.
std::size_t ww_prev_char(const std::string& s, std::size_t at) {
    if (at == 0) return 0;
    --at;
    while (at > 0 && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) --at;
    return at;
}
std::size_t ww_next_char(const std::string& s, std::size_t at) {
    if (at >= s.size()) return s.size();
    ++at;
    while (at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) ++at;
    return at;
}

}  // namespace cb::app::window::native
#endif  // _WIN32
