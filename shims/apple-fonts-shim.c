// libapple-fonts-shim.dylib, inserted into Big Sur's fontd and fontworker: lets them write their databases.
//
// Apple's SQLite protects its files with a guard, so that no other code in the process closes them by mistake, and writes them with
// guarded_pwrite_np. Darling lacks that system call and its two relatives, so every write fails and fontd keeps no fonts. A plain
// write does the same to the file. Only the check that the caller knows the guard is lost.
//
// The database belongs in the user's cache folder, which Darling does not find. Without one fontd would put it at the top of the
// prefix, so it gets a folder there that runtime/daemons.sh makes.
//
// Every function asks the real one first and steps in only if that has no answer, so this can be removed once Darling does
// (SugarplumProject/sugarplum#60).
#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <unistd.h>

// From XNU's bsd/sys/guarded.h, which is not in the SDK.
typedef uint64_t guardid_t;
extern ssize_t guarded_write_np(int, const guardid_t *, const void *, size_t);
extern ssize_t guarded_pwrite_np(int, const guardid_t *, const void *, size_t, off_t);
extern ssize_t guarded_writev_np(int, const guardid_t *, const struct iovec *, int);

// Whether the call failed because Darling does not have it. Each is asked once, as Darling logs every call that it lacks.
static bool is_missing(ssize_t written, atomic_bool *missing) {
    if (written >= 0 || errno != ENOSYS)
        return false;
    atomic_store(missing, true);
    return true;
}

static ssize_t write_guarded(int file, const guardid_t *guard, const void *bytes, size_t length) {
    static atomic_bool missing;
    if (!atomic_load(&missing)) {
        ssize_t written = guarded_write_np(file, guard, bytes, length);
        if (!is_missing(written, &missing))
            return written;
    }
    return write(file, bytes, length);
}

static ssize_t pwrite_guarded(int file, const guardid_t *guard, const void *bytes, size_t length, off_t offset) {
    static atomic_bool missing;
    if (!atomic_load(&missing)) {
        ssize_t written = guarded_pwrite_np(file, guard, bytes, length, offset);
        if (!is_missing(written, &missing))
            return written;
    }
    return pwrite(file, bytes, length, offset);
}

static ssize_t writev_guarded(int file, const guardid_t *guard, const struct iovec *parts, int count) {
    static atomic_bool missing;
    if (!atomic_load(&missing)) {
        ssize_t written = guarded_writev_np(file, guard, parts, count);
        if (!is_missing(written, &missing))
            return written;
    }
    return writev(file, parts, count);
}

static size_t cache_folder(int name, char *buffer, size_t length) {
    static const char folder[] = "/var/db/sugarplum/fonts/";
    size_t size = confstr(name, buffer, length);
    if (size != 0 || name != _CS_DARWIN_USER_CACHE_DIR || errno != EIO)
        return size;
    if (access(folder, W_OK | X_OK) != 0) {
        errno = EIO; // what confstr said, not access
        return size;
    }
    if (length > 0)
        strlcpy(buffer, folder, length);
    return sizeof(folder);
}

__attribute__((used, section("__DATA,__interpose")))
static const struct { const void *replacement, *original; } interpose[] = {
    {(const void *)write_guarded, (const void *)guarded_write_np},
    {(const void *)pwrite_guarded, (const void *)guarded_pwrite_np},
    {(const void *)writev_guarded, (const void *)guarded_writev_np},
    {(const void *)cache_folder, (const void *)confstr},
};
