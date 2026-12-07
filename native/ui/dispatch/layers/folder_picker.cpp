// The small browser over FM's PATCH (ui/folder_picker.h). The row has no folder of its own: it steps the
// folder its sound came from. So choosing a folder loads the first sound in it.

#include "ui/dispatch/dispatch_common.h"

#include "songcore/path_parts.h"
#include "ui/factory_files.h"
#include "ui/fm_patch_list.h"

#include <algorithm>
#include <string>
#include <vector>

namespace pt::ui {

namespace {

using Entry = FolderPickerEntry;

bool name_less(const std::string& a, const std::string& b) { return to_lower_ascii(a) < to_lower_ascii(b); }

std::vector<FileInfo> folders_in(FileSystem& fs, const std::string& dir) {
    std::vector<FileInfo> folders;
    for (const FileInfo& f : fs.list_files(dir))
        if (f.isDirectory && !f.isAction && !f.isRoot && !f.name.empty() && f.name[0] != '.') folders.push_back(f);
    std::sort(folders.begin(), folders.end(), factory_then_name);
    return folders;
}

// As the user sees them: FACTORY is inside the folder it is shown in.
bool is_under(FileSystem& fs, const std::string& path, const std::string& root) {
    const std::string dir = factory_shown_path(fs, path), top = factory_shown_path(fs, root);
    return dir == top || (dir.size() > top.size() && dir.compare(0, top.size() + 1, top + "/") == 0);
}

std::string last_part(const std::string& path) {
    const size_t cut = path.find_last_of('/');
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

}  // namespace

// ─── Opening and moving ──────────────────────────────────────────────────────────────────────────

bool InputDispatcher::open_folder_picker() {
    const Instrument& ins = host_.project().instruments[static_cast<size_t>(s_.currentInstrument)];
    if (ins.instrumentType != songcore::InstrumentType::FM) return false;
    FolderPickerState p;
    p.row  = FolderPickerState::For::FM_PATCH;
    p.root = fm_root_directory(fs_);
    p.isOpen        = true;
    s_.folderPicker = std::move(p);
    const std::string root = s_.folderPicker.root;
    const std::string here = fm_patch_folder(fs_, ins.fm);

    // A patch the user chose opens where it is: inside its bank, on it. The one a new instrument starts
    // on (the first of the default folder), or one from outside `<FM>`, opens on the choice of 6OP, 4OP
    // and 2OP, the cursor on the folder the patch is in.
    const std::vector<FmPatchRef>& refs = fm_patch_refs(false);
    const bool startPatch = here == fm_patch_folder(fs_, songcore::FmSettings{}) && !refs.empty() &&
                            refs[0].path == ins.fm.patchFile && refs[0].index == ins.fm.patchIndex;
    const std::string file = last_part(ins.fm.patchFile);
    if (!ins.fm.patchFile.empty() && !startPatch && is_under(fs_, here, root)) {
        folder_picker_show(here, file);
        if (fm_file_voices(fs_, ins.fm.patchFile).size() > 1) folder_picker_show_bank(ins.fm.patchFile, ins.fm.patchIndex);
        return true;
    }
    std::string       on  = file;
    const std::string dir = factory_shown_path(fs_, here);
    const std::string top = factory_shown_path(fs_, root) + "/";
    if (dir.compare(0, top.size(), top) == 0) on = dir.substr(top.size(), dir.find('/', top.size()) - top.size());
    folder_picker_show(root, on);
    return true;
}

// List `dir`: "..", its folders, then its sounds. The cursor lands on `from` (what was just left, or the
// sound playing) or the first row. ⚠️ `dir` by value: callers pass an entry's path, and the entries are
// cleared below.
void InputDispatcher::folder_picker_show(std::string dir, const std::string& from) {
    FolderPickerState& p = s_.folderPicker;
    p.dir  = dir;
    p.bank.clear();
    p.entries.clear();
    if (!p.at_root()) p.entries.push_back({Entry::Kind::UP, "..", {}, 0});
    for (const FileInfo& f : folders_in(fs_, dir)) p.entries.push_back({Entry::Kind::FOLDER, f.name, f.path, 0});

    // The sounds the row would step, in its order.
    std::vector<std::string> files;
    const std::vector<std::string>& exts = songcore::fm_extensions();
    for (const FileInfo& f : fs_.list_files(dir)) {
        if (f.isDirectory || f.isAction || f.name.empty() || f.name[0] == '.') continue;
        if (std::find(exts.begin(), exts.end(), to_lower_ascii(f.extension)) != exts.end()) files.push_back(f.path);
    }
    std::sort(files.begin(), files.end(), name_less);
    for (const std::string& f : files) p.entries.push_back({Entry::Kind::FILE, path_stem(f), f, 0});

    const size_t cut = p.root.find_last_of('/');
    p.title  = (cut == std::string::npos ? p.root : p.root.substr(cut + 1)) +
               factory_shown_path(fs_, dir).substr(p.root.size());
    p.cursor = 0;
    p.top    = 0;
    int at = 0;
    for (int i = 0; i < p.count(); ++i) {
        const Entry& e = p.entries[static_cast<size_t>(i)];
        if (e.kind != Entry::Kind::UP && !from.empty() && last_part(e.path) == from) { at = i; break; }
    }
    folder_picker_move(p, at, /*page=*/true);
}

// A bank file's voices, the cursor on `onIndex`.
void InputDispatcher::folder_picker_show_bank(std::string path, int onIndex) {
    FolderPickerState& p = s_.folderPicker;
    const std::vector<songcore::FmFileVoice> voices = fm_file_voices(fs_, path);
    p.bank = path;
    p.entries.clear();
    p.entries.push_back({Entry::Kind::UP, "..", {}, 0});
    for (size_t i = 0; i < voices.size(); ++i)
        p.entries.push_back({Entry::Kind::VOICE, voices[i].name.empty() ? path_stem(path) : voices[i].name, path,
                             static_cast<int>(i)});
    p.title += "/" + last_part(path);
    p.cursor = 0;
    p.top    = 0;
    folder_picker_move(p, onIndex + 1, /*page=*/true);
}

// Out of a bank to its folder, else one folder up; never above the root.
void InputDispatcher::folder_picker_up() {
    FolderPickerState& p = s_.folderPicker;
    if (!p.bank.empty()) {
        folder_picker_show(p.dir, last_part(p.bank));
        return;
    }
    if (p.at_root()) return;
    folder_picker_show(fs_.parent_path(p.dir), last_part(p.dir));
}

// A: ".." goes up, a folder or a bank opens, a sound loads and closes the picker.
void InputDispatcher::folder_picker_enter() {
    FolderPickerState& p = s_.folderPicker;
    const Entry* e = p.current();
    if (!e) return;
    switch (e->kind) {
        case Entry::Kind::UP:     folder_picker_up(); return;
        case Entry::Kind::FOLDER: folder_picker_show(e->path, ""); return;
        case Entry::Kind::VOICE: {
            const Entry voice = *e;
            p.isOpen = false;
            fm_pick_voice(voice.path, voice.index);
            return;
        }
        case Entry::Kind::FILE: break;
    }
    const std::string path = e->path;
    const size_t voices = fm_file_voices(fs_, path).size();
    if (voices == 0) {
        set_status(s_, "NO FM PATCH IN IT", false);
    } else if (voices == 1) {
        p.isOpen = false;
        fm_pick_voice(path, 0);
    } else {
        const Instrument& ins = host_.project().instruments[static_cast<size_t>(s_.currentInstrument)];
        folder_picker_show_bank(path, ins.fm.patchFile == path ? ins.fm.patchIndex : 0);
    }
}

GestureResult InputDispatcher::folder_picker_layer(Gesture g) {
    FolderPickerState& p = s_.folderPicker;
    switch (g) {
        case Gesture::DPAD_UP:    folder_picker_move(p, -1, /*page=*/false); break;
        case Gesture::DPAD_DOWN:  folder_picker_move(p, +1, /*page=*/false); break;
        case Gesture::DPAD_LEFT:  folder_picker_move(p, -FOLDER_PICKER_ROWS, /*page=*/true); break;
        case Gesture::DPAD_RIGHT: folder_picker_move(p, +FOLDER_PICKER_ROWS, /*page=*/true); break;
        case Gesture::R_LEFT:     folder_picker_up(); break;
        case Gesture::A:
        case Gesture::A_A:        folder_picker_enter(); break;
        case Gesture::B:
            p.isOpen = false;
            choose_preset_folder(p.row, p.dir);
            break;
        default: break;
    }
    return GestureResult::TAKEN;
}

// ─── Choosing ────────────────────────────────────────────────────────────────────────────────────

void InputDispatcher::fm_pick_voice(const std::string& path, int index) {
    Instrument& ins = host_.edit_project().instruments[static_cast<size_t>(s_.currentInstrument)];
    if (ins.instrumentType != songcore::InstrumentType::FM) return;
    if (ins.fm.patchFile == path && ins.fm.patchIndex == index) return;
    const NameFollow name = name_follows(ins);
    if (!fm_apply_voice(fs_, ins.fm, path, index)) {
        set_status(s_, "NO FM PATCH IN IT", false);
        return;
    }
    name.settle(ins);
    host_.push_instrument(s_.currentInstrument);
    fm_patch_refs(true);
    mark_modified();
}

// The row now steps `dir`: its first sound loads, or, when it holds none, the first under it (by name,
// depth first). Nothing changes when the row already steps `dir`, or a folder inside one that holds no
// sound of its own — so looking around and pressing B changes nothing.
void InputDispatcher::choose_preset_folder(FolderPickerState::For row, const std::string& dir) {
    Instrument& ins = host_.edit_project().instruments[static_cast<size_t>(s_.currentInstrument)];

    if (row == FolderPickerState::For::FM_PATCH) {
        if (ins.instrumentType != songcore::InstrumentType::FM) return;
        const std::string current = fm_patch_folder(fs_, ins.fm);
        if (is_under(fs_, current, dir) && fm_patch_list(fs_, dir).empty()) return;
        const std::string found = fm_find_patch_folder(fs_, dir);
        if (found.empty()) {
            set_status(s_, "NO PATCHES HERE", false);
            return;
        }
        if (found == current) return;
        const std::vector<FmPatchRef> list = fm_patch_list(fs_, found);
        if (list.empty()) return;
        fm_pick_voice(list[0].path, list[0].index);
    }
}

}  // namespace pt::ui
