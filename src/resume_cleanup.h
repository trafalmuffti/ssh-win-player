#pragma once
#include "resume_xml.h"
#include <set>

// UI thread. Playback restart also fires on seeks. Wait for both the restart
// and the end of initial buffering, in either order.
struct ResumeCleanupGate {
    std::set<std::string> opened;
    bool started = false;

    template<class Roll>
    bool ready(const std::string& path, bool buffering, bool video, bool saved, Roll roll) {
        if (!started || buffering || path.empty()) return false;
        started = false;
        return video && opened.insert(path).second && !saved && roll() == 0;
    }
};

// Probe each physical file once, even for archives with many saved entries.
// Never interpret a failed request as evidence that a video disappeared.
template<class Connection, class Cancelled>
static size_t CleanResumeFile(Connection& conn, const std::string& file, const std::string& playing,
                              Cancelled cancelled, std::string& err) {
    std::string xml;
    bool exists;
    if (cancelled() || !conn.readTextFile(file, xml, exists, err) || !exists ||
        xml.find("</positions>") == std::string::npos) return 0;
    std::map<std::string, ResumeEntry> entries;
    ParseResumeXml(xml, entries);
    // Shift-open can bypass the normal lookup. Also respect saves from other devices.
    if (entries.count(playing) || entries.size() > kResumeMaxEntries) return 0;

    std::map<std::string, std::vector<std::string>> keys;
    for (const auto& kv : entries) {
        const auto& key = kv.first;
        keys[key.substr(0, key.find("|/"))].push_back(key);
    }
    std::vector<std::string> paths;
    for (const auto& kv : keys) paths.push_back(kv.first);
    std::string missing;
    if (paths.empty() || cancelled() || !conn.checkMissing(paths, missing, err)) return 0;
    size_t removed = 0;
    for (size_t i = 0; i < paths.size(); ++i)
        if (missing[i] == '1')
            for (const auto& key : keys.at(paths[i])) removed += entries.erase(key);
    if (!removed) return 0;

    // A scan can take time. Abandon it if another device saved in the meantime.
    std::string latest;
    if (cancelled() || !conn.readTextFile(file, latest, exists, err) || !exists || latest != xml)
        return 0;
    if (cancelled() || !conn.writeTextFile(file, BuildResumeXml(entries), err)) return 0;
    return removed;
}
