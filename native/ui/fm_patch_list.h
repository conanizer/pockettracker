#pragma once

// What FM's PATCH row steps through: every voice of the patch files in one folder, of any mode — the
// files by name, a bank's voices in its own order. Each mode has a folder of its own, `<FM>/6OP`, `4OP`
// and `2OP`, but a file plays in its own mode wherever it is.

#include <algorithm>
#include <string>
#include <vector>

#include "songcore/fm_formats.h"
#include "songcore/model.h"
#include "ui/filesystem.h"

namespace pt::ui {

struct FmPatchRef {
    std::string path;
    int         index = 0;   // the voice inside the file
    std::string name;
};

inline std::string fm_mode_directory(FileSystem& fs, int ops) {
    const std::string parent = fs.fm_directory();
    const std::string dir    = parent + "/" + songcore::fm_mode_name(ops);
    if (!fs.is_directory(dir)) fs.create_folder(parent, songcore::fm_mode_name(ops));
    return dir;
}

// `<FM>`, with the three mode folders in it.
inline std::string fm_root_directory(FileSystem& fs) {
    for (int ops : {6, 4, 2}) fm_mode_directory(fs, ops);
    return fs.fm_directory();
}

// Every voice of `path`, each with its mode; empty when it cannot be read or holds none.
inline std::vector<songcore::FmFileVoice> fm_file_voices(FileSystem& fs, const std::string& path) {
    std::string blob;
    if (!fs.read_file(path, blob)) return {};
    const std::string ext = to_lower_ascii(path_extension(path));
    const std::vector<uint8_t> bytes(blob.begin(), blob.end());
    return songcore::fm_read_voices(bytes, ext, path_stem(path));   // an unnamed voice's name
}

inline std::vector<FmPatchRef> fm_patch_list(FileSystem& fs, const std::string& dir) {
    const std::vector<std::string>& exts = songcore::fm_extensions();
    std::vector<FileInfo> files;
    for (const FileInfo& f : fs.list_files(dir)) {
        if (f.isDirectory || f.isAction) continue;
        if (std::find(exts.begin(), exts.end(), to_lower_ascii(f.extension)) != exts.end()) files.push_back(f);
    }
    std::sort(files.begin(), files.end(),
              [](const FileInfo& a, const FileInfo& b) { return to_lower_ascii(a.name) < to_lower_ascii(b.name); });
    std::vector<FmPatchRef> out;
    for (const FileInfo& f : files) {
        const std::vector<songcore::FmFileVoice> voices = fm_file_voices(fs, f.path);
        for (size_t i = 0; i < voices.size(); ++i) out.push_back({f.path, static_cast<int>(i), voices[i].name});
    }
    return out;
}

// The first folder at or under `dir` (FACTORY first, then by name, depth first) holding a patch file;
// "" when none does.
inline std::string fm_find_patch_folder(FileSystem& fs, const std::string& dir, int depth = 4) {
    const std::vector<std::string>& exts = songcore::fm_extensions();
    std::vector<FileInfo> folders;
    for (const FileInfo& f : fs.list_files(dir)) {
        if (f.isAction) continue;
        if (f.isDirectory) folders.push_back(f);
        else if (std::find(exts.begin(), exts.end(), to_lower_ascii(f.extension)) != exts.end()) return dir;
    }
    if (depth == 0) return {};
    std::sort(folders.begin(), folders.end(), factory_then_name);
    for (const FileInfo& f : folders)
        if (std::string found = fm_find_patch_folder(fs, f.path, depth - 1); !found.empty()) return found;
    return {};
}

// The folder an instrument's PATCH row steps through: its file's own, else `6OP` when it holds patch
// files itself, else the first folder under it that does — FACTORY's DX7 banks.
inline std::string fm_patch_folder(FileSystem& fs, const songcore::FmSettings& fm) {
    if (!fm.patchFile.empty()) {
        const std::string parent = fs.parent_path(fm.patchFile);
        if (!parent.empty() && fs.is_directory(parent)) return parent;
    }
    const std::string dir   = fm_mode_directory(fs, 6);
    const std::string found = fm_find_patch_folder(fs, dir);
    return found.empty() ? dir : found;
}

// Where the instrument's own patch sits in `list`; −1 when it is not there.
inline int fm_patch_position(const std::vector<FmPatchRef>& list, const songcore::FmSettings& fm) {
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].path == fm.patchFile && list[i].index == fm.patchIndex) return static_cast<int>(i);
    return -1;
}

// Voice `index` of `path` into the instrument, and MODE with it; false when the file holds no such voice.
inline bool fm_apply_voice(FileSystem& fs, songcore::FmSettings& fm, const std::string& path, int index) {
    const std::vector<songcore::FmFileVoice> voices = fm_file_voices(fs, path);
    if (index < 0 || index >= static_cast<int>(voices.size())) return false;
    const songcore::FmFileVoice& v = voices[static_cast<size_t>(index)];
    fm.mode       = songcore::fm_mode_name(v.ops);
    fm.patchFile  = path;
    fm.patchIndex = index;
    fm.patchName  = v.name.empty() ? path_stem(path) : v.name;
    fm.patch      = v.patch;
    return true;
}

}  // namespace pt::ui
