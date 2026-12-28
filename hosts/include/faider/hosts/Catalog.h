#pragma once

// Plugins in other formats (CLAP, VST3, LV2) as Faider modifiers. A scan lists what a file or
// bundle offers; the Catalog turns each into a faider_modifier_descriptor that a Stack inserts like
// any built-in. Descriptors stay valid for the Catalog's life; a plugin's file stays loaded while
// any instance of it exists.
//
// Scanning runs the plugin's own code. Run unknown plugins' scans in a separate process first
// (tools/faider-scan, scanOutOfProcess) so one that crashes can't take Faider down with it.

#include "faider/modifier.h"

#include <memory>
#include <string>
#include <vector>

namespace faider::hosts {

enum class Format { Clap, Vst3, Lv2 };
const char* toString(Format format);

struct PluginInfo {
    Format format = Format::Clap;
    std::string path;     // the .clap / .vst3 file, or the LV2 bundle folder
    std::string id;       // the plugin's own id (CLAP id, VST3 class id as hex, LV2 URI)
    std::string name, vendor, version;
    uint32_t inputs = 0, outputs = 0;  // main audio channels
    bool window = true;  // false: a scan found it has no window of its own
};

std::vector<PluginInfo> scanClap(const std::string& path, std::string& error);
std::vector<PluginInfo> scanVst3(const std::string& path, std::string& error);
std::vector<PluginInfo> scanLv2(const std::string& bundle, std::string& error);
std::vector<PluginInfo> scan(Format format, const std::string& path, std::string& error);

// The same scan in a separate process (the faider-scan tool beside this program, or `tool`): a
// plugin that crashes or hangs while scanned is reported as an error instead.
std::vector<PluginInfo> scanOutOfProcess(Format format, const std::string& path, const std::string& tool,
                                         std::string& error, uint32_t timeoutMs = 20000);

// Where each format's plugins are normally installed on this machine.
std::vector<std::string> standardFolders(Format format);
// The plugin files (or LV2 bundles) under a folder.
std::vector<std::string> findPlugins(Format format, const std::string& folder);

class Catalog {
public:
    Catalog();
    ~Catalog();
    Catalog(const Catalog&) = delete;
    Catalog& operator=(const Catalog&) = delete;

    // The plugin as a modifier: its id is "<format>:<plugin id>". Adding the same plugin again
    // returns the same descriptor (with its file's path and details brought up to date).
    const faider_modifier_descriptor* add(const PluginInfo& info);
    const faider_modifier_descriptor* find(const std::string& modifierId) const;
    size_t size() const;
    std::vector<const faider_modifier_descriptor*> all() const;
    // A plugin that has gone (its file removed, or no longer found by a scan): no longer listed or
    // found, but its descriptor stays valid for sections still running it. Adding it again brings
    // it back. False if there was no such plugin.
    bool retire(const std::string& modifierId);

private:
    struct Entry;
    std::vector<std::unique_ptr<Entry>> entries_;
};

// (Each format's modifier table; the Catalog points its descriptors at them.)
const faider_modifier_vtable* clapVtable();
const faider_modifier_vtable* vst3Vtable();
const faider_modifier_vtable* lv2Vtable();
// What a descriptor made by a Catalog stands for.
bool clapHasWindow(const void* self);
bool vst3HasWindow(const void* self);
// Whether a running plugin has a window of its own. Asking a VST3 makes one (never shown): its own
// code runs, so this is for the scan's process.
bool hasWindow(const faider_modifier_descriptor* descriptor, const void* self);
const PluginInfo* infoOf(const faider_modifier_descriptor* descriptor);

}  // namespace faider::hosts
