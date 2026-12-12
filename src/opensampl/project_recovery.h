// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

namespace opensampl_project_recovery {
// Both paths are in the recovery directory. Flush the completed file before
// renaming it over the previous snapshot, then flush the directory entry.
inline bool replaceSnapshot(const char* staged, const char* snapshot, const char* directory) {
    const int file = ::open(staged, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0) return false;
    const bool written = ::fsync(file) == 0;
    ::close(file);
    if (!written) return false;

    const int folder = ::open(directory, O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    if (folder < 0) return false;
    const bool renamed = ::rename(staged, snapshot) == 0;
    const bool synced = renamed && ::fsync(folder) == 0;
    ::close(folder);
    return synced;
}
}
