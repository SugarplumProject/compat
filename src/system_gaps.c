// libsugarplum-system-gaps.dylib, inserted with DYLD_INSERT_LIBRARIES into apps: answers for a few system calls and IOKit
// functions that Darling lacks or refuses. TextEdit needs them to save over a file and to find one by its name in the open panel
// (SugarplumProject/sugarplum#104).
//
// Every function asks the real one first, and steps in only if that has no answer. So each of them goes quiet once Darling can
// do it, and can then be removed.
#include <errno.h>
#include <limits.h>
#include <mach/mach.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/attr.h>
#include <sys/stat.h>
#include <unistd.h>

#include <IOKit/hidsystem/event_status_driver.h>

// --- the keyboard and mouse times
//
// Darling has no IOHIDSystem, so they are all 0. A file list then takes every letter that is typed for the start of a new name,
// because it waits for the next one for twice the time before a key repeats. These are the defaults of Big Sur, in seconds.

// Deprecated, but Big Sur's frameworks call them.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static double key_repeat_threshold(NXEventHandle handle) {
    double seconds = NXKeyRepeatThreshold(handle);
    return seconds > 0 ? seconds : 0.5;
}

static double key_repeat_interval(NXEventHandle handle) {
    double seconds = NXKeyRepeatInterval(handle);
    return seconds > 0 ? seconds : 0.083333;
}

static double click_time(NXEventHandle handle) {
    double seconds = NXClickTime(handle);
    return seconds > 0 ? seconds : 0.5;
}

// --- accessx_np
//
// Whether the user may do several things with several files. CoreServicesInternal asks it before it replaces a file. Darling does
// not have the system call. This follows access_extended() in XNU's vfs_syscalls.c, with access() for the rights.

// Whether the user may delete the file: that is up to its folder. Returns 0 or an error number.
static int check_delete(const char *path, const struct stat *file) {
    char folder[PATH_MAX];
    // The lookup follows links, so the folder is the one of the file that a link leads to.
    if (realpath(path, folder) == NULL)
        return errno;
    char *slash = strrchr(folder, '/');
    slash[slash == folder] = '\0';
    struct stat parent;
    if (access(folder, W_OK | X_OK) != 0 || stat(folder, &parent) != 0)
        return errno;
    uid_t user = getuid();
    // In a folder such as /tmp, only the owner of the file or of the folder may delete it.
    if ((parent.st_mode & S_ISVTX) && user != 0 && user != file->st_uid && user != parent.st_uid)
        return EACCES;
    return 0;
}

// Whether the user has all these rights to a file that is there. Returns 0 or an error number.
static int check_rights(const char *path, int rights) {
    int mode = F_OK;
    if (rights & _ACCESS_EXTENDED_MASK) {
        if (rights & (_READ_OK | _REXT_OK))
            mode |= R_OK;
        if (rights & (_WRITE_OK | _APPEND_OK | _RMFILE_OK | _WEXT_OK))
            mode |= W_OK;
        if (rights & _EXECUTE_OK)
            mode |= X_OK;
    } else {
        mode = rights & (R_OK | W_OK | X_OK);
    }
    if (access(path, mode) != 0)
        return errno;
    if ((rights & (_WATTR_OK | _WPERM_OK | _CHOWN_OK | _DELETE_OK)) == 0)
        return 0;
    struct stat file;
    if (stat(path, &file) != 0)
        return errno;
    if ((rights & (_WATTR_OK | _WPERM_OK | _CHOWN_OK)) && getuid() != 0 && getuid() != file.st_uid)
        return EPERM;
    return (rights & _DELETE_OK) ? check_delete(path, &file) : 0;
}

// The table is a list of descriptors with the names behind it. How many descriptors there are only shows from where the first
// name starts. Returns 0 or an error number, and writes to `results` only if it returns 0.
static int check_table(const struct accessx_descriptor *descriptors, size_t size, int *results) {
    struct accessx_descriptor table[ACCESSX_MAX_TABLESIZE / sizeof(struct accessx_descriptor)];
    int answers[ACCESSX_MAX_DESCRIPTORS];
    if (size > sizeof(table))
        return ENOMEM;
    if (size < sizeof(table[0]) + 2)
        return EINVAL;
    if (descriptors == NULL)
        return EFAULT;
    // In a copy, because the last byte ends the last name whatever it is.
    memcpy(table, descriptors, size);
    ((char *)table)[size - 1] = '\0';

    size_t most = (size - 2) / sizeof(table[0]);
    size_t count = most;
    for (size_t i = 0; i < count; i++) {
        size_t offset = table[i].ad_name_offset;
        size_t index = offset / sizeof(table[0]);
        // A name must be behind the descriptor and in the table. 0 stands for the name before, which the first one lacks.
        if (index > most || offset >= size || (index != 0 && index <= i) || (index == 0 && i == 0))
            return EINVAL;
        if (index != 0 && index < count)
            count = index;
    }
    if (count > ACCESSX_MAX_DESCRIPTORS)
        return ENOMEM;

    const char *name = NULL;
    int lookup = 0;
    for (size_t i = 0; i < count; i++) {
        if (table[i].ad_name_offset != 0) {
            name = (const char *)table + table[i].ad_name_offset;
            lookup = access(name, F_OK) == 0 ? 0 : errno;
        }
        if (lookup == 0)
            answers[i] = check_rights(name, table[i].ad_flags);
        else if (lookup == ENOENT || lookup == EACCES || lookup == EPERM || lookup == ENOTDIR)
            answers[i] = lookup;
        else
            return lookup;
    }
    if (results == NULL)
        return EFAULT;
    memcpy(results, answers, count * sizeof(answers[0]));
    return 0;
}

static int sugarplum_accessx_np(const struct accessx_descriptor *descriptors, size_t size, int *results, uid_t user) {
    int before = errno;
    int result = accessx_np(descriptors, size, results, user);
    if (result == 0 || errno != ENOSYS)
        return result;
    int error = check_table(descriptors, size, results);
    errno = error != 0 ? error : before;
    return error != 0 ? -1 : 0;
}

// --- setattrlist
//
// Linux cannot set the date a file was created. Darling refuses the whole call then, also the other attributes in it, and
// CoreServicesInternal gives up replacing a file. So leave that date out and set the rest. The new file keeps its own date.

// The same call without the date. The caller has checked that it asks for it. Returns -1 with errno if it fails.
static int set_without_date(const char *path, const struct attrlist *attributes, const char *buffer, size_t size, uint32_t options) {
    const size_t date = sizeof(struct timespec);
    // The buffer has the attributes in the order of their bits. Of those that can be set, one comes before the date.
    size_t start = (attributes->commonattr & ATTR_CMN_SCRIPT) ? sizeof(text_encoding_t) : 0;
    struct attrlist rest = *attributes;
    rest.commonattr &= ~ATTR_CMN_CRTIME;
    if ((rest.commonattr | rest.volattr | rest.dirattr | rest.fileattr | rest.forkattr) == 0) {
        // Nothing is left to set, but a file that is missing is still an error.
        struct stat file;
        return (options & FSOPT_NOFOLLOW) ? lstat(path, &file) : stat(path, &file);
    }
    _Alignas(8) char small[256];
    size_t length = size - date;
    char *copy = length <= sizeof(small) ? small : malloc(length);
    if (copy == NULL)
        return -1;
    memcpy(copy, buffer, start);
    // An attribute of variable size is behind the others, and its place is given relative to the reference to it. Both move by
    // the same distance.
    memcpy(copy + start, buffer + start + date, length - start);
    int result = setattrlist(path, &rest, copy, length, options);
    int error = errno;
    if (copy != small)
        free(copy);
    errno = error;
    return result;
}

static int sugarplum_setattrlist(const char *path, void *list, void *buffer, size_t size, uint32_t options) {
    const struct attrlist *attributes = list;
    int before = errno;
    int result = setattrlist(path, list, buffer, size, options);
    if (result == 0 || errno != EINVAL || attributes == NULL || buffer == NULL)
        return result;
    // An attribute with a lower bit than these two cannot be set at all, so it is what the call was refused for.
    if (attributes->bitmapcount != ATTR_BIT_MAP_COUNT || !(attributes->commonattr & ATTR_CMN_CRTIME) ||
        (attributes->commonattr & (ATTR_CMN_SCRIPT - 1)) != 0)
        return result;
    size_t needed = sizeof(struct timespec) + ((attributes->commonattr & ATTR_CMN_SCRIPT) ? sizeof(text_encoding_t) : 0);
    if (size < needed)
        return result;
    result = set_without_date(path, attributes, buffer, size, options);
    if (result == 0)
        errno = before;
    return result;
}

// build-overlays.sh checks that there are five, and which functions they replace.
__attribute__((used)) static const struct {
    const void *replacement;
    const void *replacee;
} interpose_system_gaps[] __attribute__((section("__DATA,__interpose"))) = {
    {(const void *)(uintptr_t)&key_repeat_threshold, (const void *)(uintptr_t)&NXKeyRepeatThreshold},
    {(const void *)(uintptr_t)&key_repeat_interval, (const void *)(uintptr_t)&NXKeyRepeatInterval},
    {(const void *)(uintptr_t)&click_time, (const void *)(uintptr_t)&NXClickTime},
    {(const void *)(uintptr_t)&sugarplum_accessx_np, (const void *)(uintptr_t)&accessx_np},
    {(const void *)(uintptr_t)&sugarplum_setattrlist, (const void *)(uintptr_t)&setattrlist},
};
#pragma clang diagnostic pop
