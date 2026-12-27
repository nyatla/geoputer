#pragma once

#include "../../DatasetId.h"
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace geoputer {

inline constexpr std::string_view ManagedRoot = "/geoputer";
inline constexpr std::string_view ManagedDatasets = "/geoputer/dataset";
inline constexpr std::string_view ManagedLogs = "/geoputer/logs";
inline constexpr std::string_view ManagedExports = "/geoputer/export";
inline constexpr size_t ManagedNameBytes = 128;
inline constexpr size_t ManagedPathBytes = ManagedDatasets.size() + 1 + DatasetId::Capacity + ManagedNameBytes + 1;

enum class ManagedFolder : uint8_t { Invalid, Root, Geoputer, Datasets, Dataset, Logs, Export };
enum class DatasetFileChange : uint8_t { Mkdir, Remove, Move };

struct ManagedPath {
    ManagedFolder folder = ManagedFolder::Invalid;
    std::string_view dataset, name;
    bool directory() const { return name.empty(); }
};

inline char fatLower(char ch) { return ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch; }

inline bool fatNameEqual(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (fatLower(a[i]) != fatLower(b[i])) return false;
    return true;
}

inline bool managedName(std::string_view name) {
    if (name.empty() || name.size() >= ManagedNameBytes || name.front() == '.' || name.back() == '.' ||
        name.back() == ' ' || name.find('~') != name.npos) return false;
    for (unsigned char ch : name) {
        if (ch < 32 || ch == 127 || std::string_view("/\\:\"*?<>|").find(ch) != name.npos) return false;
    }
    return true;
}

inline std::string_view datasetPathId(std::string_view path) {
    if (path.size() <= ManagedDatasets.size() || path[ManagedDatasets.size()] != '/' ||
        !fatNameEqual(path.substr(0, ManagedDatasets.size()), ManagedDatasets)) return {};
    path.remove_prefix(ManagedDatasets.size() + 1);
    return path.substr(0, path.find('/'));
}

inline bool protectedManagedFolder(std::string_view path) {
    return path == "/" || fatNameEqual(path, ManagedRoot) || fatNameEqual(path, ManagedDatasets) ||
           fatNameEqual(path, ManagedLogs) || fatNameEqual(path, ManagedExports);
}

inline ManagedPath managedPath(std::string_view path) {
    if (path.size() > 1 && path.back() == '/') path.remove_suffix(1);
    if (path == "/") return {ManagedFolder::Root, {}, {}};
    if (path == ManagedRoot) return {ManagedFolder::Geoputer, {}, {}};
    if (path == ManagedDatasets) return {ManagedFolder::Datasets, {}, {}};
    for (const auto folder : {ManagedFolder::Logs, ManagedFolder::Export}) {
        const auto root = folder == ManagedFolder::Logs ? ManagedLogs : ManagedExports;
        if (path == root) return {folder, {}, {}};
        if (path.size() > root.size() && path[root.size()] == '/' && path.substr(0, root.size()) == root) {
            const auto name = path.substr(root.size() + 1);
            if (managedName(name)) return {folder, {}, name};
        }
    }
    const auto id = datasetPathId(path);
    if (!DatasetId::valid(id) || path.substr(0, ManagedDatasets.size()) != ManagedDatasets) return {};
    const auto end = ManagedDatasets.size() + 1 + id.size();
    if (end == path.size()) return {ManagedFolder::Dataset, id, {}};
    const auto name = path.substr(end + 1);
    return managedName(name) ? ManagedPath{ManagedFolder::Dataset, id, name} : ManagedPath{};
}

inline std::string_view managedChild(ManagedFolder folder, unsigned index) {
    if (folder == ManagedFolder::Root) return index == 0 ? "geoputer" : "";
    constexpr std::string_view children[]{"dataset", "logs", "export"};
    return folder == ManagedFolder::Geoputer && index < 3 ? children[index] : "";
}

} // namespace geoputer
