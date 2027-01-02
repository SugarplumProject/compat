// libsugarplum-system-gaps.dylib, inserted with DYLD_INSERT_LIBRARIES into apps: answers for a few system calls and IOKit
// functions that Darling lacks or refuses. TextEdit needs them to save over a file and to find one by its name in the open panel
// (SugarplumProject/sugarplum#104), every app that scrolls needs them for a touchpad (SugarplumProject/sugarplum#28), and every
// app that writes an SQLite database needs them for that (SugarplumProject/sugarplum#149).
//
// Every function asks the real one first, and steps in only if that has no answer. The functions on a work interval ask it unless
// the interval is one of ours, which the real ones do not know. So each of them goes quiet once Darling can do it, and can then be
// removed. Only mk_timer_arm_leeway and the guarded writes stop asking, once they have found out that Darling cannot do it.
#include <errno.h>
#include <limits.h>
#include <mach/mach.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/attr.h>
#include <sys/stat.h>
#include <sys/uio.h>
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

// --- mk_timer_arm_leeway
//
// Arms a timer that may go off a little late. AppKit waits with it for the next frame while fingers scroll, and stops the app if
// it fails. Darling has mk_timer_arm, but not this trap. A timer that is not late is right for any leeway.

// The SDK lacks the header. This is mach/mk_timer.h in XNU 7195, and Big Sur's AppKit passes the arguments in this order.
kern_return_t mk_timer_arm(mach_port_name_t name, uint64_t expire_time);
kern_return_t mk_timer_arm_leeway(mach_port_name_t name, uint64_t mk_timer_flags, uint64_t mk_timer_expire_time, uint64_t mk_timer_leeway);

// Whether the trap is known to be missing. Darling prints a line for every one that it does not have, and this is for every frame.
static atomic_bool leeway_is_missing;

static kern_return_t arm_with_leeway(mach_port_name_t name, uint64_t flags, uint64_t expire_time, uint64_t leeway) {
    if (atomic_load_explicit(&leeway_is_missing, memory_order_relaxed))
        return mk_timer_arm(name, expire_time);
    kern_return_t result = mk_timer_arm_leeway(name, flags, expire_time, leeway);
    // A timer that cannot be armed at all is no sign that the trap is missing.
    if (result == KERN_SUCCESS || mk_timer_arm(name, expire_time) != KERN_SUCCESS)
        return result;
    atomic_store_explicit(&leeway_is_missing, true, memory_order_relaxed);
    return KERN_SUCCESS;
}

// --- work intervals
//
// They tell the scheduler by when a frame has to be ready. While fingers scroll, AppKit makes one for every frame, and stops the
// app if it gets none. Darling does not have the system call, and its functions on an instance only print their names. An
// interval is a hint, so one that does nothing is a correct answer.
//
// The SDK lacks the header. The first three and the types are from sys/work_interval.h in XNU 7195. Apple does not publish
// the functions on an instance, so those are read off the code of Big Sur's libsystem_kernel.

typedef struct work_interval *work_interval_t;
typedef struct work_interval_instance *work_interval_instance_t;

int work_interval_create(work_interval_t *interval_handle, uint32_t flags);
int work_interval_join(work_interval_t interval_handle);
int work_interval_leave(void);
work_interval_instance_t work_interval_instance_alloc(work_interval_t interval_handle);
void work_interval_instance_free(work_interval_instance_t instance);
void work_interval_instance_set_start(work_interval_instance_t instance, uint64_t start);
void work_interval_instance_set_finish(work_interval_instance_t instance, uint64_t finish);
void work_interval_instance_set_deadline(work_interval_instance_t instance, uint64_t deadline);
// Darling's libsystem_kernel lacks this one. In the prefix it comes from src/libsystem_eligibility_compat.c, which libSystem
// exports too.
void work_interval_instance_set_complexity(work_interval_instance_t instance, uint64_t complexity);
int work_interval_instance_start(work_interval_instance_t instance);
int work_interval_instance_update(work_interval_instance_t instance);
int work_interval_instance_finish(work_interval_instance_t instance);

// The flags of AppKit's scrolling: WORK_INTERVAL_TYPE_CA_CLIENT and WORK_INTERVAL_FLAG_JOINABLE. Only these are ours:
// libdispatch and CoreAudio make other types, get along without them, and use functions on them that are not replaced here.
#define SCROLLING_INTERVAL 0x30000001u

// Stands for every interval that we hand out. Only its address counts.
static char our_interval;

// Whether this thread joined it and has not left. A thread is in one interval at most.
static _Thread_local bool in_our_interval;

// An instance of ours starts with the address of our_interval. A real one starts with the number of its interval.
struct our_instance {
    const void *interval;
};

static int is_our_instance(work_interval_instance_t instance) {
    return instance != NULL && ((const struct our_instance *)(const void *)instance)->interval == &our_interval;
}

static int sugarplum_interval_create(work_interval_t *interval_handle, uint32_t flags) {
    int before = errno;
    int result = work_interval_create(interval_handle, flags);
    if (result == 0 || errno != ENOSYS || flags != SCROLLING_INTERVAL || interval_handle == NULL)
        return result;
    *interval_handle = (work_interval_t)(void *)&our_interval;
    errno = before;
    return 0;
}

static int sugarplum_interval_join(work_interval_t interval_handle) {
    if ((void *)interval_handle == &our_interval) {
        in_our_interval = true;
        return 0;
    }
    int result = work_interval_join(interval_handle);
    if (result == 0)
        in_our_interval = false;
    return result;
}

// Takes no interval, so only the thread says whether it is ours that it leaves. For every other thread nothing changes.
static int sugarplum_interval_leave(void) {
    int before = errno;
    int result = work_interval_leave();
    if (result != 0 && (errno != ENOSYS || !in_our_interval))
        return result;
    in_our_interval = false;
    errno = before;
    return 0;
}

static work_interval_instance_t sugarplum_instance_alloc(work_interval_t interval_handle) {
    if ((void *)interval_handle != &our_interval)
        return work_interval_instance_alloc(interval_handle);
    struct our_instance *instance = malloc(sizeof(*instance));
    if (instance != NULL)
        instance->interval = &our_interval;
    return (work_interval_instance_t)(void *)instance;
}

static void sugarplum_instance_free(work_interval_instance_t instance) {
    if (is_our_instance(instance))
        free(instance);
    else
        work_interval_instance_free(instance);
}

static void sugarplum_instance_set_start(work_interval_instance_t instance, uint64_t start) {
    if (!is_our_instance(instance))
        work_interval_instance_set_start(instance, start);
}

static void sugarplum_instance_set_finish(work_interval_instance_t instance, uint64_t finish) {
    if (!is_our_instance(instance))
        work_interval_instance_set_finish(instance, finish);
}

static void sugarplum_instance_set_deadline(work_interval_instance_t instance, uint64_t deadline) {
    if (!is_our_instance(instance))
        work_interval_instance_set_deadline(instance, deadline);
}

static void sugarplum_instance_set_complexity(work_interval_instance_t instance, uint64_t complexity) {
    if (!is_our_instance(instance))
        work_interval_instance_set_complexity(instance, complexity);
}

static int sugarplum_instance_start(work_interval_instance_t instance) {
    return is_our_instance(instance) ? 0 : work_interval_instance_start(instance);
}

static int sugarplum_instance_update(work_interval_instance_t instance) {
    return is_our_instance(instance) ? 0 : work_interval_instance_update(instance);
}

static int sugarplum_instance_finish(work_interval_instance_t instance) {
    return is_our_instance(instance) ? 0 : work_interval_instance_finish(instance);
}

// --- guarded writes
//
// Writing to a file that was opened with a guard, a number that protects it from code that does not know it. Apple's SQLite writes
// its databases like this. Darling opens and closes such files, but does not have the system calls that write to them, so every
// database stayed empty with "disk I/O error". Darling does not keep the guard of a file either, so a plain write is the same.
//
// The SDK lacks the header. This is sys/guarded.h in XNU 7195.
typedef uint64_t guardid_t;
ssize_t guarded_write_np(int fd, const guardid_t *guard, const void *buffer, size_t size);
ssize_t guarded_pwrite_np(int fd, const guardid_t *guard, const void *buffer, size_t size, off_t offset);
ssize_t guarded_writev_np(int fd, const guardid_t *guard, const struct iovec *parts, int count);

// Whether the system calls are known to be missing. Darling prints a line for every one that it does not have, and a database is
// written in many small parts.
static atomic_bool guarded_write_is_missing, guarded_pwrite_is_missing, guarded_writev_is_missing;

// Whether to write without the guard, after the system call gave `result`. Sets errno if not even that can be done.
static bool write_plainly(atomic_bool *is_missing, ssize_t result, const guardid_t *guard, int before) {
    if (result != -1 || errno != ENOSYS)
        return false;
    atomic_store_explicit(is_missing, true, memory_order_relaxed);
    // The system reads the guard before anything else.
    errno = guard != NULL ? before : EFAULT;
    return guard != NULL;
}

static ssize_t sugarplum_guarded_write(int fd, const guardid_t *guard, const void *buffer, size_t size) {
    int before = errno;
    ssize_t result = -1;
    errno = ENOSYS;
    if (!atomic_load_explicit(&guarded_write_is_missing, memory_order_relaxed)) {
        errno = before;
        result = guarded_write_np(fd, guard, buffer, size);
    }
    return write_plainly(&guarded_write_is_missing, result, guard, before) ? write(fd, buffer, size) : result;
}

static ssize_t sugarplum_guarded_pwrite(int fd, const guardid_t *guard, const void *buffer, size_t size, off_t offset) {
    int before = errno;
    ssize_t result = -1;
    errno = ENOSYS;
    if (!atomic_load_explicit(&guarded_pwrite_is_missing, memory_order_relaxed)) {
        errno = before;
        result = guarded_pwrite_np(fd, guard, buffer, size, offset);
    }
    return write_plainly(&guarded_pwrite_is_missing, result, guard, before) ? pwrite(fd, buffer, size, offset) : result;
}

static ssize_t sugarplum_guarded_writev(int fd, const guardid_t *guard, const struct iovec *parts, int count) {
    int before = errno;
    ssize_t result = -1;
    errno = ENOSYS;
    if (!atomic_load_explicit(&guarded_writev_is_missing, memory_order_relaxed)) {
        errno = before;
        result = guarded_writev_np(fd, guard, parts, count);
    }
    return write_plainly(&guarded_writev_is_missing, result, guard, before) ? writev(fd, parts, count) : result;
}

// build-overlays.sh checks that there are twenty-one, and which functions they replace.
__attribute__((used)) static const struct {
    const void *replacement;
    const void *replacee;
} interpose_system_gaps[] __attribute__((section("__DATA,__interpose"))) = {
    {(const void *)(uintptr_t)&key_repeat_threshold, (const void *)(uintptr_t)&NXKeyRepeatThreshold},
    {(const void *)(uintptr_t)&key_repeat_interval, (const void *)(uintptr_t)&NXKeyRepeatInterval},
    {(const void *)(uintptr_t)&click_time, (const void *)(uintptr_t)&NXClickTime},
    {(const void *)(uintptr_t)&sugarplum_accessx_np, (const void *)(uintptr_t)&accessx_np},
    {(const void *)(uintptr_t)&sugarplum_setattrlist, (const void *)(uintptr_t)&setattrlist},
    {(const void *)(uintptr_t)&arm_with_leeway, (const void *)(uintptr_t)&mk_timer_arm_leeway},
    {(const void *)(uintptr_t)&sugarplum_interval_create, (const void *)(uintptr_t)&work_interval_create},
    {(const void *)(uintptr_t)&sugarplum_interval_join, (const void *)(uintptr_t)&work_interval_join},
    {(const void *)(uintptr_t)&sugarplum_interval_leave, (const void *)(uintptr_t)&work_interval_leave},
    {(const void *)(uintptr_t)&sugarplum_instance_alloc, (const void *)(uintptr_t)&work_interval_instance_alloc},
    {(const void *)(uintptr_t)&sugarplum_instance_free, (const void *)(uintptr_t)&work_interval_instance_free},
    {(const void *)(uintptr_t)&sugarplum_instance_set_start, (const void *)(uintptr_t)&work_interval_instance_set_start},
    {(const void *)(uintptr_t)&sugarplum_instance_set_finish, (const void *)(uintptr_t)&work_interval_instance_set_finish},
    {(const void *)(uintptr_t)&sugarplum_instance_set_deadline, (const void *)(uintptr_t)&work_interval_instance_set_deadline},
    {(const void *)(uintptr_t)&sugarplum_instance_set_complexity, (const void *)(uintptr_t)&work_interval_instance_set_complexity},
    {(const void *)(uintptr_t)&sugarplum_instance_start, (const void *)(uintptr_t)&work_interval_instance_start},
    {(const void *)(uintptr_t)&sugarplum_instance_update, (const void *)(uintptr_t)&work_interval_instance_update},
    {(const void *)(uintptr_t)&sugarplum_instance_finish, (const void *)(uintptr_t)&work_interval_instance_finish},
    {(const void *)(uintptr_t)&sugarplum_guarded_write, (const void *)(uintptr_t)&guarded_write_np},
    {(const void *)(uintptr_t)&sugarplum_guarded_pwrite, (const void *)(uintptr_t)&guarded_pwrite_np},
    {(const void *)(uintptr_t)&sugarplum_guarded_writev, (const void *)(uintptr_t)&guarded_writev_np},
};
#pragma clang diagnostic pop
