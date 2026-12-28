#include "faider/control/Plugins.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace faider::control {

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace {

fs::path pathOf(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

std::string idOf(const hosts::PluginInfo& p) { return std::string(hosts::toString(p.format)) + ":" + p.id; }

// The path as compared: whole, lower case, with forward slashes and no trailing one.
std::string comparable(const std::string& utf8) {
    std::error_code ec;
    fs::path p = fs::weakly_canonical(pathOf(utf8), ec);
    if (ec) p = pathOf(utf8);
    const auto u8 = p.generic_u8string();
    std::string s(u8.begin(), u8.end());
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

bool inside(const std::string& path, const std::string& folder) {
    const std::string p = comparable(path), f = comparable(folder);
    return p.size() > f.size() && p.compare(0, f.size(), f) == 0 && p[f.size()] == '/';
}

}  // namespace

Json pluginJson(const hosts::PluginInfo& p) {
    return {{"format", hosts::toString(p.format)}, {"path", p.path},       {"id", p.id},         {"name", p.name},
            {"vendor", p.vendor},                  {"version", p.version}, {"inputs", p.inputs}, {"outputs", p.outputs},
            {"window", p.window}};
}

std::optional<hosts::PluginInfo> pluginFromJson(const Json& j) {
    if (!j.is_object()) return std::nullopt;
    const std::string format = j.value("format", "");
    hosts::PluginInfo info;
    if (format == "clap") info.format = hosts::Format::Clap;
    else if (format == "vst3") info.format = hosts::Format::Vst3;
    else if (format == "lv2") info.format = hosts::Format::Lv2;
    else return std::nullopt;
    try {
        info.path = j.value("path", "");
        info.id = j.value("id", "");
        info.name = j.value("name", info.id);
        info.vendor = j.value("vendor", "");
        info.version = j.value("version", "");
        info.inputs = j.value("inputs", 0u);
        info.outputs = j.value("outputs", 0u);
        info.window = j.value("window", true);  // (a list from before it was asked: as if it had one)
    } catch (const Json::exception&) {
        return std::nullopt;
    }
    if (info.path.empty() || info.id.empty()) return std::nullopt;
    return info;
}

bool pluginPresent(const hosts::PluginInfo& info) {
    std::error_code ec;
    return fs::exists(pathOf(info.path), ec);
}

Json pluginsJson(const hosts::Catalog& catalog) {
    Json list = Json::array();
    for (const auto* d : catalog.all())
        if (const auto* p = hosts::infoOf(d)) list.push_back(pluginJson(*p));
    return list;
}

size_t addPlugins(hosts::Catalog& catalog, const Json& list) {
    size_t gone = 0;
    if (!list.is_array()) return 0;
    for (const Json& j : list)
        if (auto info = pluginFromJson(j)) {
            if (pluginPresent(*info)) catalog.add(*info);
            else ++gone;
        }
    return gone;
}

bool savePlugins(const hosts::Catalog& catalog, const std::string& path, std::string& error) {
    std::error_code ec;
    const fs::path target = pathOf(path);
    fs::create_directories(target.parent_path(), ec);
    fs::path temp = target;
    temp += ".new";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "can't write " + path;
            return false;
        }
        out << Json{{"version", 1}, {"plugins", pluginsJson(catalog)}}.dump(2);
        if (!out) {
            error = "can't write " + path;
            return false;
        }
    }
    fs::rename(temp, target, ec);
    if (ec) {
        error = "can't replace " + path + ": " + ec.message();
        return false;
    }
    return true;
}

size_t loadPlugins(hosts::Catalog& catalog, const std::string& path) {
    std::ifstream in(pathOf(path), std::ios::binary);
    if (!in) return 0;
    std::stringstream text;
    text << in.rdbuf();
    const Json j = Json::parse(text.str(), nullptr, false);
    if (j.is_discarded() || !j.is_object()) return 0;
    return addPlugins(catalog, j.value("plugins", Json::array()));
}

size_t forgetMissing(hosts::Catalog& catalog, const std::vector<hosts::PluginInfo>& found, const std::vector<std::string>& folders) {
    std::set<std::string> seen;
    for (const auto& p : found) {
        catalog.add(p);
        seen.insert(idOf(p));
    }
    size_t gone = 0;
    for (const auto* d : catalog.all()) {
        const auto* p = hosts::infoOf(d);
        if (!p || seen.count(idOf(*p))) continue;
        const bool scannedThere = std::any_of(folders.begin(), folders.end(), [&](const std::string& f) { return inside(p->path, f); });
        if (scannedThere || !pluginPresent(*p)) gone += catalog.retire(idOf(*p)) ? 1 : 0;
    }
    return gone;
}

}  // namespace faider::control
