#pragma once

// The preset folders the stepped rows walk — FM's PATCH, SCALE, GROOVE, the reverb, the delay,
// THEME — each read from disk once and kept until asked again (`force`) or forgotten.

#include "songcore/model.h"
#include "ui/filesystem.h"
#include "ui/fm_patch_list.h"
#include "ui/preset_folder.h"

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace pt::ui {

class PresetLists {
  public:
    explicit PresetLists(FileSystem& fs) : fs_(fs) {}

    const std::vector<FolderPreset<songcore::Scale>>& scale(bool force) {
        return cached(scale_, force, scale_preset_list);
    }
    const std::vector<FolderPreset<songcore::Groove>>& groove(bool force) {
        return cached(groove_, force, groove_preset_list);
    }
    const std::vector<FolderPreset<NamedReverb>>& reverb(bool force) {
        return cached(reverb_, force, reverb_preset_list);
    }
    const std::vector<FolderPreset<NamedDelay>>& delay(bool force) {
        return cached(delay_, force, delay_preset_list);
    }
    const std::vector<FolderPreset<Theme>>& theme(bool force) {
        return cached(theme_, force, theme_preset_list);
    }

    // `ins`'s PATCH row: its folder's patches for its mode, empty off FM. Keyed on the patch's file and
    // mode, so a frame that changed neither touches no disk.
    const std::vector<FmPatchRef>& fm_patches(const songcore::Instrument& ins, bool force) {
        if (ins.instrumentType != songcore::InstrumentType::FM) {
            fmPatches_.clear();
            fmFolder_.clear();
            return fmPatches_;
        }
        const int ops = songcore::fm_mode_ops(ins.fm.mode);
        if (force || ins.fm.patchFile != fmKey_ || ops != fmOps_ || fmFolder_.empty()) {
            fmFolder_  = fm_patch_folder(fs_, ins.fm);
            fmPatches_ = fm_patch_list(fs_, fmFolder_, ops);
            fmKey_     = ins.fm.patchFile;
            fmOps_     = ops;
        }
        return fmPatches_;
    }

    // `f` runs before each preset file is opened or deleted — slow on Android, so the song is fed ahead.
    void before_file_read(const std::function<void()>& f) {
        scale_.files.beforeRead = groove_.files.beforeRead = reverb_.files.beforeRead = f;
        delay_.files.beforeRead = theme_.files.beforeRead = f;
    }

    // Every folder listed again on its next use: after a save, a file may have joined. Only files
    // whose size or time changed are opened again.
    void forget() {
        scale_.read = groove_.read = reverb_.read = delay_.read = theme_.read = false;
    }

    // The same when the screen (`screen`, any number that names it) is not the one last seen: a file
    // may have come or gone while another screen was up.
    void forget_on_move(int screen) {
        if (screen == screen_) return;
        forget();
        screen_ = screen;
    }

  private:
    template <typename T, typename Read>
    const std::vector<FolderPreset<T>>& cached(PresetFolderCache<T>& c, bool force, Read read) {
        if (force || !c.read) {
            c.files.copies.clear();
            c.list = read(fs_, &c.files);
            c.read = true;
            drop_copies(c.files);
        }
        return c.list;
    }

    // Factory copies an earlier version wrote into the folders: the same preset is built in and the list
    // hides them, so they only cost a slow read each. Tried once per file, so a refused delete (a
    // read-only card) is not retried on every list.
    template <typename T>
    void drop_copies(const PresetFileMemo<T>& memo) {
        for (const std::string& p : memo.copies) {
            if (!dropTried_.insert(p).second) continue;
            if (memo.beforeRead) memo.beforeRead();   // a delete is as slow as a read on Android
            fs_.delete_path(p);
        }
    }

    FileSystem& fs_;
    std::set<std::string> dropTried_;

    std::vector<FmPatchRef> fmPatches_;
    std::string             fmFolder_;
    std::string             fmKey_;   // the patch file it was read for
    int                     fmOps_ = 0;

    PresetFolderCache<songcore::Scale>  scale_;
    PresetFolderCache<songcore::Groove> groove_;
    PresetFolderCache<NamedReverb>      reverb_;
    PresetFolderCache<NamedDelay>       delay_;
    PresetFolderCache<Theme>            theme_;
    int                                 screen_ = -1;
};

}  // namespace pt::ui
