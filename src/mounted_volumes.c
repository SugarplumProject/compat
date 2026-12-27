// libsugarplum-mounted-volumes.dylib, inserted with DYLD_INSERT_LIBRARIES into apps: adds the volumes that the prefix's links
// lead to to the list of mounted volumes.
//
// Darling's getfsstat lists only the prefix's own mounts. But statfs of a path that a link of the prefix leads out to Linux
// names another volume, such as /Volumes/SystemRoot. DesktopServices, Finder's file code, which the save and open panels use
// too, looks a folder's volume up in the list, does not find it and crashes. This library asks statfs about the places that
// an app starts from and adds the volumes that are not in the list.
//
// Darling's fsgetpath looks for the root folder of a volume in the same list, so it can't name the root of such a volume by its
// ID. Finder keeps folders as file reference URLs, which are IDs, and without the volume's root it has no node for any folder
// on it, the desktop included. The library answers that question for the volumes it adds.
//
// It is for Darling only. On macOS every volume that statfs names is in the list.
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/fsgetpath.h>
#include <sys/mount.h>
#include <sys/param.h>

// Paths whose volumes are added. Those of the second list are in the home folder; "" is the folder itself.
static const char *const system_paths[] = {"/Volumes/SystemRoot", "/dev", "/private/tmp"};
static const char *const home_paths[] = {"", "/Desktop", "/Documents", "/Downloads"};

enum {
    SYSTEM_PATHS = sizeof(system_paths) / sizeof(system_paths[0]),
    HOME_PATHS = sizeof(home_paths) / sizeof(home_paths[0]),
    // How many of the real volumes are compared with ours when the caller only wants the number. A prefix has a few. The list
    // is on the stack, about 2 KB for each.
    COMPARED = 16,
    // The object ID of every volume's root folder.
    ROOT_ID = 2,
};

// Add the volume of a path at list[count] unless it is listed already or there is no room. Returns the new count.
static int add_volume(struct statfs *list, int capacity, int count, const char *path) {
    struct statfs volume;
    if (count >= capacity || statfs(path, &volume) != 0 || volume.f_mntonname[0] == '\0')
        return count;
    for (int i = 0; i < count; i++) {
        if (strncmp(list[i].f_mntonname, volume.f_mntonname, sizeof(volume.f_mntonname)) == 0)
            return count;
    }
    // As for the system's own hidden volumes: Finder shows no disk for it on the desktop.
    volume.f_flags |= MNT_DONTBROWSE;
    list[count] = volume;
    return count + 1;
}

// Add the volumes of all the paths. Returns the new count.
static int add_volumes(struct statfs *list, int capacity, int count) {
    for (int i = 0; i < SYSTEM_PATHS; i++)
        count = add_volume(list, capacity, count, system_paths[i]);
    const char *home = getenv("HOME");
    if (home == NULL || home[0] != '/')
        return count;
    for (int i = 0; i < HOME_PATHS; i++) {
        char path[PATH_MAX];
        int length = snprintf(path, sizeof(path), "%s%s", home, home_paths[i]);
        if (length > 0 && (size_t)length < sizeof(path))
            count = add_volume(list, capacity, count, path);
    }
    return count;
}

// How many volumes there are with ours. With more than COMPARED real ones, one of ours may be counted twice. That is harmless:
// the number is only good for the size of the caller's buffer, and the next call returns how many it wrote.
static int count_volumes(int flags) {
    struct statfs list[COMPARED + SYSTEM_PATHS + HOME_PATHS];
    int listed = getfsstat(list, COMPARED * (int)sizeof(list[0]), flags);
    if (listed < 0)
        return listed;
    int total = listed;
    if (listed >= COMPARED) {
        listed = COMPARED;
        total = getfsstat(NULL, 0, flags);
        if (total < 0)
            return total;
    }
    return total + add_volumes(list, sizeof(list) / sizeof(list[0]), listed) - listed;
}

static int sugarplum_getfsstat(struct statfs *list, int size, int flags) {
    int before = errno;
    int count;
    if (list == NULL) {
        count = count_volumes(flags);
    } else {
        count = getfsstat(list, size, flags);
        int capacity = size > 0 ? size / (int)sizeof(*list) : 0;
        // A full buffer has no room for ours, and the answer is then how many fit.
        if (count >= 0)
            count = count < capacity ? add_volumes(list, capacity, count) : capacity;
    }
    if (count >= 0)
        errno = before;
    return count;
}

static ssize_t sugarplum_fsgetpath(char *path, size_t size, fsid_t *volume, uint64_t object) {
    int before = errno;
    ssize_t length = fsgetpath(path, size, volume, object);
    // ENOTSUP: Darling does not know the volume.
    if (length >= 0 || errno != ENOTSUP || object != ROOT_ID)
        return length;
    struct statfs list[SYSTEM_PATHS + HOME_PATHS];
    int count = add_volumes(list, sizeof(list) / sizeof(list[0]), 0);
    for (int i = 0; i < count; i++) {
        if (memcmp(&list[i].f_fsid, volume, sizeof(*volume)) != 0)
            continue;
        // The length has the terminating NUL in it, as the kernel's.
        size_t needed = strlen(list[i].f_mntonname) + 1;
        if (needed > size) {
            errno = ENOSPC;
            return -1;
        }
        memcpy(path, list[i].f_mntonname, needed);
        errno = before;
        return (ssize_t)needed;
    }
    errno = ENOTSUP;
    return -1;
}

// build-overlays.sh checks that there are two of these, and that getfsstat is the variant with 64-bit inodes, which Big Sur's
// code imports.
__attribute__((used)) static const struct {
    const void *replacement;
    const void *replacee;
} interpose_getfsstat[] __attribute__((section("__DATA,__interpose"))) = {
    {(const void *)(uintptr_t)&sugarplum_getfsstat, (const void *)(uintptr_t)&getfsstat},
};

__attribute__((used)) static const struct {
    const void *replacement;
    const void *replacee;
} interpose_fsgetpath[] __attribute__((section("__DATA,__interpose"))) = {
    {(const void *)(uintptr_t)&sugarplum_fsgetpath, (const void *)(uintptr_t)&fsgetpath},
};
