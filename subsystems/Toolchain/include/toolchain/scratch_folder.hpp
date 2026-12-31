// toolchain/scratch_folder.hpp -- a folder of this program's own for the files a build and a judge make, which goes when the program ends.
//
// Below `parent` the folders are "bodyverify", "bodyverify-2", -3 ... : a program holds the first whose lock file (bodyverify-2.lock) is free, until it
// ends. What a killed program left there is put aside at once (bodyverify-2.old) and deleted beside the work, and so is what is in the other folders that
// no running program holds; a folder that a program holds is never touched, and no junction or link is followed.
#pragma once

#include <filesystem>
#include <memory>
#include <thread>

namespace cb::toolchain {

class ScratchFolder {
public:
    // `keeps`: the files stay when the program ends, to be looked at, and later programs leave the folder alone until somebody deletes it.
    ScratchFolder(std::filesystem::path parent, bool keeps);
    ScratchFolder(const ScratchFolder&) = delete;
    ScratchFolder& operator=(const ScratchFolder&) = delete;
    ~ScratchFolder();

    const std::filesystem::path& path() const { return folder_; }
    // Waits until what others left is deleted.
    void finish_clearing();

private:
    struct Clearing;

    void put_aside() const;

    std::filesystem::path parent_, folder_;
    bool keeps_ = false;
    std::shared_ptr<Clearing> clearing_;        // none: every folder is taken, and this one is not the program's own
    std::thread thread_;
};

}  // namespace cb::toolchain
