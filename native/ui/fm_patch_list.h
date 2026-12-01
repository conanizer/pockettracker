#pragma once

// What FM's PATCH row steps through: every voice of a mode's files in one folder — the files by name,
// a bank's voices in its own order. A mode's own folder is `<FM>/6OP`, `4OP` or `2OP`.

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

// Every voice of `path` in an `ops`-operator mode; empty when it cannot be read or holds none.
inline std::vector<songcore::FmFileVoice> fm_file_voices(FileSystem& fs, const std::string& path, int ops) {
    std::string blob;
    if (!fs.read_file(path, blob)) return {};
    const std::string ext = to_lower_ascii(path_extension(path));
    const std::vector<uint8_t> bytes(blob.begin(), blob.end());
    return songcore::fm_read_voices(bytes, ext, ops, path_stem(path));   // an unnamed voice's name
}

inline std::vector<FmPatchRef> fm_patch_list(FileSystem& fs, const std::string& dir, int ops) {
    const std::vector<std::string>& exts = songcore::fm_mode_extensions(ops);
    std::vector<FileInfo> files;
    for (const FileInfo& f : fs.list_files(dir)) {
        if (f.isDirectory || f.isAction) continue;
        if (std::find(exts.begin(), exts.end(), to_lower_ascii(f.extension)) != exts.end()) files.push_back(f);
    }
    std::sort(files.begin(), files.end(),
              [](const FileInfo& a, const FileInfo& b) { return to_lower_ascii(a.name) < to_lower_ascii(b.name); });
    std::vector<FmPatchRef> out;
    for (const FileInfo& f : files) {
        const std::vector<songcore::FmFileVoice> voices = fm_file_voices(fs, f.path, ops);
        for (size_t i = 0; i < voices.size(); ++i) out.push_back({f.path, static_cast<int>(i), voices[i].name});
    }
    return out;
}

// The first folder at or under `dir` (FACTORY first, then by name, depth first) holding a file of the
// mode; "" when none does.
inline std::string fm_find_patch_folder(FileSystem& fs, const std::string& dir, int ops, int depth = 4) {
    const std::vector<std::string>& exts = songcore::fm_mode_extensions(ops);
    std::vector<FileInfo> folders;
    for (const FileInfo& f : fs.list_files(dir)) {
        if (f.isAction) continue;
        if (f.isDirectory) folders.push_back(f);
        else if (std::find(exts.begin(), exts.end(), to_lower_ascii(f.extension)) != exts.end()) return dir;
    }
    if (depth == 0) return {};
    std::sort(folders.begin(), folders.end(), factory_then_name);
    for (const FileInfo& f : folders)
        if (std::string found = fm_find_patch_folder(fs, f.path, ops, depth - 1); !found.empty()) return found;
    return {};
}

// The folder an instrument's PATCH row steps through: its file's own, else its mode's — or, when that
// holds none of the mode's files, the first folder under it that does.
inline std::string fm_patch_folder(FileSystem& fs, const songcore::FmSettings& fm) {
    if (!fm.patchFile.empty()) {
        const std::string parent = fs.parent_path(fm.patchFile);
        if (!parent.empty() && fs.is_directory(parent)) return parent;
    }
    const int         ops   = songcore::fm_mode_ops(fm.mode);
    const std::string dir   = fm_mode_directory(fs, ops);
    const std::string found = fm_find_patch_folder(fs, dir, ops);
    return found.empty() ? dir : found;
}

// Where the instrument's own patch sits in `list`; −1 when it is not there.
inline int fm_patch_position(const std::vector<FmPatchRef>& list, const songcore::FmSettings& fm) {
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].path == fm.patchFile && list[i].index == fm.patchIndex) return static_cast<int>(i);
    return -1;
}

// Voice `index` of `path` into the instrument; false when the file holds no such voice for the mode
// asked, or for any mode. A file decides the mode: one read in another switches the instrument to it.
inline bool fm_apply_voice(FileSystem& fs, songcore::FmSettings& fm, const std::string& path, int index, int ops) {
    std::vector<songcore::FmFileVoice> voices = fm_file_voices(fs, path, ops);
    if (voices.empty()) {
        for (int other : {6, 4, 2}) {
            if (other == ops) continue;
            voices = fm_file_voices(fs, path, other);
            if (!voices.empty()) { ops = other; break; }
        }
    }
    if (index < 0 || index >= static_cast<int>(voices.size())) return false;
    fm.mode       = songcore::fm_mode_name(ops);
    fm.patchFile  = path;
    fm.patchIndex = index;
    fm.patchName  = voices[static_cast<size_t>(index)].name.empty() ? path_stem(path)
                                                                     : voices[static_cast<size_t>(index)].name;
    fm.patch      = voices[static_cast<size_t>(index)].patch;
    return true;
}

}  // namespace pt::ui
