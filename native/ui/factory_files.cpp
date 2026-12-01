#include "ui/factory_files.h"

#include <algorithm>

#include "fm_bank_files.h"   // generated from native/presets/fm/ (native/CMakeLists.txt)

namespace pt::ui {

namespace {

struct FactoryFile {
    std::string path;                       // under "factory:"
    const unsigned char* bytes = nullptr;
    size_t      size = 0;
};

// Made on the first use: the FM files are read where they lie.
const std::vector<FactoryFile>& factory_files() {
    static const std::vector<FactoryFile> kFiles = [] {
        std::vector<FactoryFile> out;
        for (const fm_bank_files::File& f : fm_bank_files::FILES)
            out.push_back({std::string("FM/") + f.path, f.bytes, f.size});
        return out;
    }();
    return kFiles;
}

std::string under_prefix(const std::string& path) {
    return path.substr(std::char_traits<char>::length(FACTORY_PRESET_PREFIX));
}

// Where the FACTORY folders hang: each one's path, and the user's folder it is shown in.
struct Mount {
    const char* factory;   // under "factory:"
    const char* folder;    // the user's folder, by its last name
    std::string (FileSystem::*parent)();
};
const Mount MOUNTS[] = {
    {"FM/6OP", "6OP", &FileSystem::fm_directory},
    {"FM/4OP", "4OP", &FileSystem::fm_directory},
    {"FM/2OP", "2OP", &FileSystem::fm_directory},
};

std::string shown_in(FileSystem& fs, const Mount& m) { return (fs.*m.parent)() + "/" + m.folder; }

}  // namespace

std::string factory_shown_path(FileSystem& fs, const std::string& path) {
    if (!is_factory_path(path)) return path;
    const std::string rel = under_prefix(path);
    for (const Mount& m : MOUNTS) {
        const std::string at = m.factory;
        if (rel == at || rel.compare(0, at.size() + 1, at + "/") == 0)
            return shown_in(fs, m) + "/" + FACTORY_FOLDER_NAME + rel.substr(at.size());
    }
    return path;
}

bool FactoryFileSystem::read_file(const std::string& path, std::string& out) {
    if (!is_factory_path(path)) return fs_.read_file(path, out);
    const std::string rel = under_prefix(path);
    for (const FactoryFile& f : factory_files()) {
        if (f.path != rel) continue;
        out.assign(reinterpret_cast<const char*>(f.bytes), f.size);
        return true;
    }
    return false;
}

std::vector<FileInfo> FactoryFileSystem::list_files(const std::string& directory) {
    std::vector<FileInfo> out;
    if (!is_factory_path(directory)) {
        out = fs_.list_files(directory);
        // By its last name first: asking for the app's folders costs a lookup on Android.
        const std::string name = path_name(directory);
        for (const Mount& m : MOUNTS) {
            if (name != m.folder || directory != shown_in(fs_, m)) continue;
            FileInfo f;
            f.path        = std::string(FACTORY_PRESET_PREFIX) + m.factory;
            f.name        = FACTORY_FOLDER_NAME;
            f.isDirectory = true;
            f.isFactory   = true;
            out.push_back(std::move(f));
        }
        return out;
    }
    const std::string in = under_prefix(directory) + "/";
    for (const FactoryFile& f : factory_files()) {
        if (f.path.compare(0, in.size(), in) != 0) continue;
        const size_t slash = f.path.find('/', in.size());
        FileInfo info;
        info.name        = f.path.substr(in.size(), slash == std::string::npos ? slash : slash - in.size());
        info.path        = directory + "/" + info.name;
        info.isDirectory = slash != std::string::npos;
        info.isFactory   = true;
        if (info.isDirectory) {
            const bool listed = std::any_of(out.begin(), out.end(), [&info](const FileInfo& o) {
                return o.isDirectory && o.name == info.name;
            });
            if (listed) continue;
        } else {
            info.extension = path_extension(info.name);
            info.size      = static_cast<int64_t>(f.size);
        }
        out.push_back(std::move(info));
    }
    return out;
}

bool FactoryFileSystem::file_exists(const std::string& path) {
    if (!is_factory_path(path)) return fs_.file_exists(path);
    const std::string rel = under_prefix(path);
    const std::vector<FactoryFile>& files = factory_files();
    return is_directory(path) ||
           std::any_of(files.begin(), files.end(), [&rel](const FactoryFile& f) { return f.path == rel; });
}

bool FactoryFileSystem::is_directory(const std::string& path) {
    if (!is_factory_path(path)) return fs_.is_directory(path);
    const std::string in = under_prefix(path) + "/";
    const std::vector<FactoryFile>& files = factory_files();
    return std::any_of(files.begin(), files.end(),
                       [&in](const FactoryFile& f) { return f.path.compare(0, in.size(), in) == 0; });
}

std::string FactoryFileSystem::parent_path(const std::string& path) {
    if (!is_factory_path(path)) return fs_.parent_path(path);
    const std::string rel = under_prefix(path);
    for (const Mount& m : MOUNTS)
        if (rel == m.factory) return shown_in(fs_, m);
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

}  // namespace pt::ui
