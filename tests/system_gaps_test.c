// Tests src/system_gaps.c on the Mac, which has what Darling lacks: the library's answers are compared with the system's own.
// `just test` builds and runs it. It writes only in the empty directory that it is given.
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/attr.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <IOKit/hidsystem/event_status_driver.h>

static int real_accessx(const struct accessx_descriptor *descriptors, size_t size, int *results) {
    return accessx_np(descriptors, size, results, 0);
}
static int real_setattrlist(const char *path, void *list, void *buffer, size_t size, uint32_t options) {
    return setattrlist(path, list, buffer, size, options);
}

// What Darling answers, or another error for the tests that the library then stays out of it.
static int accessx_error = ENOSYS, setattrlist_error = EINVAL, setattrlist_calls;
// If this is set, the call without the date is only recorded there.
static char *recorded;
static size_t recorded_size;
static double system_time;
static int fake_accessx(const struct accessx_descriptor *descriptors, size_t size, int *results, uid_t user) {
    (void)descriptors, (void)size, (void)results, (void)user;
    errno = accessx_error;
    return -1;
}
static int fake_setattrlist(const char *path, void *list, void *buffer, size_t size, uint32_t options) {
    setattrlist_calls++;
    if (((struct attrlist *)list)->commonattr & ATTR_CMN_CRTIME) {
        errno = setattrlist_error;
        return -1;
    }
    if (recorded != NULL) {
        memcpy(recorded, buffer, size);
        recorded_size = size;
        return 0;
    }
    return real_setattrlist(path, list, buffer, size, options);
}
static double fake_time(NXEventHandle handle) {
    (void)handle;
    return system_time;
}

// The real functions on work intervals. `interval_error` is what Darling fails with, or 0 for a system that has them.
typedef struct work_interval *work_interval_t;
typedef struct work_interval_instance *work_interval_instance_t;
static int interval_error = ENOSYS, joined_result = 11, forwarded;
static uint64_t forwarded_value;
// What they hand out: an interval, and an instance that starts with the interval's number.
static uint64_t their_interval[3], their_instance[7] = {123};
static int fake_interval_create(work_interval_t *interval_handle, uint32_t flags) {
    (void)flags;
    if (interval_error != 0) {
        errno = interval_error;
        return -1;
    }
    *interval_handle = (work_interval_t)(void *)their_interval;
    return 0;
}
static int fake_interval_join(work_interval_t interval_handle) {
    forwarded++;
    return (void *)interval_handle == their_interval ? joined_result : -1;
}
static int leave_calls;
static int fake_interval_leave(void) {
    leave_calls++;
    if (interval_error != 0) {
        errno = interval_error;
        return -1;
    }
    return 0;
}
static work_interval_instance_t fake_instance_alloc(work_interval_t interval_handle) {
    forwarded++;
    return (void *)interval_handle == their_interval ? (work_interval_instance_t)(void *)their_instance : NULL;
}
static void fake_instance_free(work_interval_instance_t instance) {
    (void)instance;
    forwarded++;
}
static void fake_instance_set(work_interval_instance_t instance, uint64_t value) {
    (void)instance;
    forwarded++;
    forwarded_value = value;
}
static int fake_instance_do(work_interval_instance_t instance) {
    forwarded++;
    return instance != NULL ? 12 : -1;
}

// The timer that was armed last, and what arming fails with. Without the trap for the leeway, Darling answers KERN_FAILURE.
static kern_return_t arm_result, leeway_result = KERN_FAILURE;
static int arm_calls, leeway_calls;
static uint64_t armed[4];
static kern_return_t fake_timer_arm(mach_port_name_t name, uint64_t expire_time) {
    arm_calls++;
    armed[0] = name, armed[1] = expire_time;
    return arm_result;
}
static kern_return_t fake_timer_arm_leeway(mach_port_name_t name, uint64_t flags, uint64_t expire_time, uint64_t leeway) {
    leeway_calls++;
    armed[0] = name, armed[1] = expire_time, armed[2] = flags, armed[3] = leeway;
    return leeway_result;
}

// What a guarded write fails with, or 0 for a system that has them, which then says that it wrote 77 bytes.
static int guarded_error = ENOSYS, guarded_calls;
static ssize_t guarded_result(void) {
    guarded_calls++;
    if (guarded_error == 0)
        return 77;
    errno = guarded_error;
    return -1;
}
static ssize_t fake_guarded_write(int fd, const uint64_t *guard, const void *buffer, size_t size) {
    (void)fd, (void)guard, (void)buffer, (void)size;
    return guarded_result();
}
static ssize_t fake_guarded_pwrite(int fd, const uint64_t *guard, const void *buffer, size_t size, off_t offset) {
    (void)fd, (void)guard, (void)buffer, (void)size, (void)offset;
    return guarded_result();
}
static ssize_t fake_guarded_writev(int fd, const uint64_t *guard, const struct iovec *parts, int count) {
    (void)fd, (void)guard, (void)parts, (void)count;
    return guarded_result();
}

#define guarded_write_np fake_guarded_write
#define guarded_pwrite_np fake_guarded_pwrite
#define guarded_writev_np fake_guarded_writev
#define accessx_np fake_accessx
#define setattrlist fake_setattrlist
#define NXKeyRepeatThreshold fake_time
#define NXKeyRepeatInterval fake_time
#define NXClickTime fake_time
#define work_interval_create fake_interval_create
#define work_interval_join fake_interval_join
#define work_interval_leave fake_interval_leave
#define mk_timer_arm fake_timer_arm
#define mk_timer_arm_leeway fake_timer_arm_leeway
#define work_interval_instance_alloc fake_instance_alloc
#define work_interval_instance_free fake_instance_free
#define work_interval_instance_set_start fake_instance_set
#define work_interval_instance_set_finish fake_instance_set
#define work_interval_instance_set_deadline fake_instance_set
#define work_interval_instance_set_complexity fake_instance_set
#define work_interval_instance_start fake_instance_do
#define work_interval_instance_update fake_instance_do
#define work_interval_instance_finish fake_instance_do
#include "../src/system_gaps.c"

#define CHECK(condition, ...)                                                                                                  \
    do {                                                                                                                       \
        if (!(condition)) {                                                                                                    \
            fprintf(stderr, "FAIL line %d: ", __LINE__);                                                                       \
            fprintf(stderr, __VA_ARGS__);                                                                                      \
            fputc('\n', stderr);                                                                                               \
            exit(1);                                                                                                           \
        }                                                                                                                      \
    } while (0)

enum { MOST = 120, UNTOUCHED = -7 };

// Ours and the system's answer to the same table must be the same, with the same error, and leave the table alone.
static int same_answer(const void *table, size_t size, const char *what) {
    int ours[MOST], theirs[MOST];
    for (int i = 0; i < MOST; i++)
        ours[i] = theirs[i] = UNTOUCHED;
    char *before = malloc(size + 1);
    memcpy(before, table, size);
    errno = 0;
    int their_result = real_accessx(table, size, theirs), their_error = errno;
    errno = 0;
    int our_result = sugarplum_accessx_np(table, size, ours, 0), our_error = errno;
    CHECK(our_result == their_result && our_error == their_error, "%s: %d errno %d, the system %d errno %d", what, our_result, our_error,
          their_result, their_error);
    for (int i = 0; i < MOST; i++)
        CHECK(ours[i] == theirs[i], "%s: answer %d is %d, the system's %d", what, i, ours[i], theirs[i]);
    CHECK(memcmp(before, table, size) == 0, "%s: the table was changed", what);
    free(before);
    return our_result;
}

static int same_for(const char *path, int rights) {
    struct {
        struct accessx_descriptor descriptor;
        char name[2048];
    } table = {{sizeof(struct accessx_descriptor), rights, {0, 0}}, ""};
    char what[2200];
    strlcpy(table.name, path, sizeof(table.name));
    snprintf(what, sizeof(what), "rights %#x of %.100s", rights, path);
    return same_answer(&table, sizeof(table.descriptor) + strlen(table.name) + 1, what);
}

static void make_file(const char *path, mode_t mode) {
    int file = open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
    CHECK(file >= 0 && fchmod(file, mode) == 0 && close(file) == 0, "cannot make %s", path);
}

static void test_accessx(void) {
    CHECK(mkdir("open", 0755) == 0 && mkdir("shut", 0755) == 0 && mkdir("dark", 0755) == 0, "mkdir");
    make_file("open/file", 0644);
    make_file("open/read-only", 0444);
    make_file("open/none", 0);
    make_file("open/program", 0755);
    make_file("shut/file", 0644);
    make_file("dark/file", 0644);
    CHECK(symlink("../shut/file", "open/link") == 0 && symlink("nothing", "open/broken") == 0 && symlink("loop", "loop") == 0, "symlink");
    CHECK(chmod("shut", 0555) == 0 && chmod("dark", 0) == 0, "chmod");
    const char *paths[] = {"open/file", "open/read-only", "open/none", "open/program", "open", "open/", "shut/file", "shut", "dark/file",
                           "open/link", "open/broken", "open/missing", "open/file/below", "", ".", "/", "/etc/hosts", "/usr", "/usr/bin/true"};
    // _WATTR_OK and what is like it is only compared on our own files: the system lets others in by lists that Darling has not.
    const int rights[] = {F_OK, R_OK, W_OK, X_OK, R_OK | W_OK, _READ_OK, _WRITE_OK, _EXECUTE_OK, _DELETE_OK, _APPEND_OK, _RATTR_OK,
                          _REXT_OK, _WEXT_OK, _RPERM_OK, _READ_OK | _WRITE_OK, _WRITE_OK | _DELETE_OK};
    const int owner_rights[] = {_WATTR_OK, _WPERM_OK};
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        int system_file = paths[i][0] == '/';
        // The Mac protects its system files beyond their permissions.
        for (size_t j = 0; j < sizeof(rights) / sizeof(rights[0]) && !system_file; j++)
            same_for(paths[i], rights[j]);
        for (size_t j = 0; j < sizeof(owner_rights) / sizeof(owner_rights[0]) && !system_file; j++)
            same_for(paths[i], owner_rights[j]);
        for (size_t j = 0; j < 6 && system_file; j++)
            same_for(paths[i], rights[j]);
    }
    // These fail the call as a whole.
    char longest[1500];
    memset(longest, 'a', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = '\0';
    CHECK(same_for("loop", R_OK) == -1 && errno == ELOOP, "a loop of links: errno %d", errno);
    CHECK(same_for(longest, R_OK) == -1 && errno == ENAMETOOLONG, "a name that is too long: errno %d", errno);

    // Several names, one for two descriptors, and the names not in order.
    struct accessx_descriptor table[8];
    const size_t one = sizeof(table[0]);
    char *names = (char *)&table[3];
    memset(table, 0, sizeof(table));
    strlcpy(names, "open/missing", 16);
    strlcpy(names + 16, "open/read-only", 16);
    table[0] = (struct accessx_descriptor){(unsigned)(3 * one + 16), _READ_OK, {0, 0}};
    table[1] = (struct accessx_descriptor){0, _WRITE_OK, {0, 0}};
    table[2] = (struct accessx_descriptor){(unsigned)(3 * one), _READ_OK, {0, 0}};
    CHECK(same_answer(table, 5 * one, "three descriptors") == 0, "three descriptors failed");
    table[2].ad_name_offset = 0;
    table[0].ad_name_offset = (unsigned)(3 * one);
    CHECK(same_answer(table, 5 * one, "a missing file for three") == 0, "a missing file failed the call");
    // The last byte is the end of the name, whatever it is.
    CHECK(same_answer(table, 3 * one + 12, "a name without an end") == 0, "a name without an end failed");

    // Offsets that are wrong, and sizes at the limits.
    const unsigned offsets[] = {0, 1, 15, 16, 17, 47, 48, 79, 80, 81, 4000, UINT_MAX};
    for (int entry = 0; entry < 3; entry++) {
        for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            struct accessx_descriptor changed[8];
            char what[80];
            memcpy(changed, table, sizeof(table));
            changed[entry].ad_name_offset = offsets[i];
            snprintf(what, sizeof(what), "offset %u in descriptor %d", offsets[i], entry);
            same_answer(changed, 5 * one, what);
        }
    }
    for (size_t size = 0; size <= 6 * one; size++)
        same_answer(table, size, "a short table");
    // In the last 16 bytes of the table, but behind its end.
    table[0].ad_name_offset = (unsigned)(one + 4);
    CHECK(same_answer(table, one + 2, "a name behind the end") == -1 && errno == EINVAL, "a name behind the end: errno %d", errno);
    table[0].ad_name_offset = (unsigned)(3 * one);
    static struct accessx_descriptor large[ACCESSX_MAX_TABLESIZE / sizeof(struct accessx_descriptor) + 1];
    for (size_t count = 99; count <= 101; count++) {
        memset(large, 0, sizeof(large));
        large[0].ad_name_offset = (unsigned)(count * one);
        strlcpy((char *)&large[count], "open/file", one);
        CHECK(same_answer(large, (count + 1) * one, "about 100 descriptors") == (count > ACCESSX_MAX_DESCRIPTORS ? -1 : 0), "%zu descriptors",
              count);
    }
    memset(large, 0, sizeof(large));
    large[0].ad_name_offset = one;
    strlcpy((char *)&large[1], "open/file", one);
    CHECK(same_answer(large, ACCESSX_MAX_TABLESIZE, "the largest table") == 0, "the largest table failed");
    CHECK(same_answer(large, ACCESSX_MAX_TABLESIZE + 1, "a table that is too large") == -1 && errno == ENOMEM, "a table that is too large");

    int result;
    CHECK(sugarplum_accessx_np(NULL, 100, &result, 0) == -1 && errno == EFAULT, "no table: errno %d", errno);
    CHECK(sugarplum_accessx_np(table, 5 * one, NULL, 0) == -1 && errno == EFAULT, "no place for the answers: errno %d", errno);
    errno = 42;
    CHECK(sugarplum_accessx_np(large, 2 * one, &result, 0) == 0 && errno == 42, "errno is %d after an answer", errno);
    accessx_error = EFAULT;
    CHECK(sugarplum_accessx_np(large, 2 * one, &result, 0) == -1 && errno == EFAULT, "another error of the system was replaced");
    CHECK(chmod("dark", 0755) == 0 && chmod("shut", 0755) == 0, "chmod back");
}

static struct stat stat_of(const char *path) {
    struct stat file;
    CHECK(lstat(path, &file) == 0, "no %s", path);
    return file;
}

static void test_setattrlist(void) {
    make_file("dated", 0644);
    CHECK(symlink("nothing", "dangling") == 0, "symlink");
    const struct timespec born = stat_of("dated").st_birthtimespec, old = {1000000000, 0};
    // Later than the date of creation, which the Mac would otherwise move back to it.
    const struct timespec changed = {born.tv_sec + 1000, 0};
    struct attrlist list = {.bitmapcount = ATTR_BIT_MAP_COUNT, .commonattr = ATTR_CMN_CRTIME | ATTR_CMN_MODTIME | ATTR_CMN_ACCESSMASK};
#pragma pack(push, 4)
    struct {
        struct timespec created, modified;
        uint32_t mode;
    } plain = {old, changed, 0600};
    struct {
        struct timespec created;
        char finder[32];
        uint32_t mode;
        attrreference_t name; // relative to itself, as the reference to a list of rights is
        char text[600];
    } large = {.created = old, .finder = "TEXTttxt", .mode = 0640};
#pragma pack(pop)
    errno = 42;
    CHECK(sugarplum_setattrlist("dated", &list, &plain, sizeof(plain), 0) == 0 && errno == 42, "date, time and mode: errno %d", errno);
    struct stat file = stat_of("dated");
    CHECK((file.st_mode & 07777) == 0600 && file.st_mtimespec.tv_sec == changed.tv_sec, "the mode is %o, the time %ld", file.st_mode,
          file.st_mtimespec.tv_sec);
    CHECK(file.st_birthtimespec.tv_sec == born.tv_sec, "the date was set to %ld", file.st_birthtimespec.tv_sec);
    CHECK(list.commonattr & ATTR_CMN_CRTIME && plain.created.tv_sec == old.tv_sec, "the caller's list or buffer was changed");

    // More than the small buffer holds.
    list.commonattr = ATTR_CMN_CRTIME | ATTR_CMN_FNDRINFO | ATTR_CMN_ACCESSMASK;
    CHECK(sugarplum_setattrlist("dated", &list, &large, sizeof(large), 0) == 0, "a large buffer: errno %d", errno);
    char finder[32] = "";
    CHECK(getxattr("dated", XATTR_FINDERINFO_NAME, finder, sizeof(finder), 0, 0) == 32 && memcmp(finder, "TEXTttxt", 8) == 0, "the Finder's data");
    CHECK((stat_of("dated").st_mode & 07777) == 0640, "the mode after the Finder's data is %o", stat_of("dated").st_mode);

    // Every size around that of the small buffer, with what comes before the date.
    char sent[300], expected[300], got[300];
    for (size_t i = 0; i < sizeof(sent); i++)
        sent[i] = (char)(i * 7);
    recorded = got;
    for (size_t size = 20; size <= sizeof(sent); size++) {
        list.commonattr = ATTR_CMN_SCRIPT | ATTR_CMN_CRTIME | ATTR_CMN_EXTENDED_SECURITY;
        memcpy(expected, sent, 4);
        memcpy(expected + 4, sent + 20, size - 20);
        CHECK(sugarplum_setattrlist("dated", &list, sent, size, 0) == 0 && recorded_size == size - 16 &&
                  memcmp(got, expected, size - 16) == 0, "the rest of a buffer of %zu bytes", size);
    }
    recorded = NULL;

    // The date alone.
    list.commonattr = ATTR_CMN_CRTIME;
    setattrlist_calls = 0;
    errno = 42;
    CHECK(sugarplum_setattrlist("dated", &list, &plain, 16, 0) == 0 && errno == 42 && setattrlist_calls == 1, "the date alone: errno %d", errno);
    CHECK(sugarplum_setattrlist("missing", &list, &plain, 16, 0) == -1 && errno == ENOENT, "the date of no file: errno %d", errno);
    CHECK(sugarplum_setattrlist("dangling", &list, &plain, 16, 0) == -1 && errno == ENOENT, "the date behind a broken link: errno %d", errno);
    CHECK(sugarplum_setattrlist("dangling", &list, &plain, 16, FSOPT_NOFOLLOW) == 0, "the date of a link: errno %d", errno);

    // Not ours to answer.
    setattrlist_calls = 0;
    CHECK(sugarplum_setattrlist("dated", &list, &plain, 15, 0) == -1 && errno == EINVAL, "a buffer too short for the date");
    list.commonattr = ATTR_CMN_CRTIME | ATTR_CMN_SCRIPT;
    CHECK(sugarplum_setattrlist("dated", &list, &plain, 19, 0) == -1 && errno == EINVAL, "a buffer too short for both");
    list.commonattr = ATTR_CMN_CRTIME | ATTR_CMN_OBJTYPE;
    CHECK(sugarplum_setattrlist("dated", &list, &large, sizeof(large), 0) == -1 && errno == EINVAL, "an attribute that cannot be set");
    list.commonattr = ATTR_CMN_CRTIME;
    list.bitmapcount = 4;
    CHECK(sugarplum_setattrlist("dated", &list, &plain, 16, 0) == -1 && errno == EINVAL, "a list of the wrong size");
    list.bitmapcount = ATTR_BIT_MAP_COUNT;
    CHECK(sugarplum_setattrlist("dated", &list, NULL, 16, 0) == -1 && errno == EINVAL, "no buffer");
    setattrlist_error = EPERM;
    CHECK(sugarplum_setattrlist("dated", &list, &plain, 16, 0) == -1 && errno == EPERM, "another error of the system was replaced");
    CHECK(setattrlist_calls == 6, "%d calls of the system for six that are not ours", setattrlist_calls);
}

static void test_times(void) {
    CHECK(key_repeat_threshold(0) == 0.5 && key_repeat_interval(0) == 0.083333 && click_time(0) == 0.5, "the defaults");
    system_time = 0.25;
    CHECK(key_repeat_threshold(0) == 0.25 && key_repeat_interval(0) == 0.25 && click_time(0) == 0.25, "the system's own times");
}

// Sets everything on the instance and runs it through a frame. Every function must answer with `result`.
static void run_frame(work_interval_instance_t instance, int result) {
    void (*const set[])(work_interval_instance_t, uint64_t) = {sugarplum_instance_set_start, sugarplum_instance_set_finish,
                                                               sugarplum_instance_set_deadline, sugarplum_instance_set_complexity};
    for (uint64_t i = 0; i < sizeof(set) / sizeof(set[0]); i++) {
        int before = forwarded;
        set[i](instance, 100 + i);
        CHECK(forwarded == before || forwarded_value == 100 + i, "value %llu arrived as %llu", 100 + i, forwarded_value);
    }
    CHECK(sugarplum_instance_start(instance) == result, "start");
    CHECK(sugarplum_instance_update(instance) == result, "update");
    CHECK(sugarplum_instance_finish(instance) == result, "finish");
}

static void test_work_intervals(void) {
    // Darling has none, so ours stand in. AppKit makes an instance for every frame.
    work_interval_t interval = NULL;
    errno = 42;
    CHECK(sugarplum_interval_create(&interval, SCROLLING_INTERVAL) == 0 && interval != NULL && errno == 42, "create: errno %d", errno);
    CHECK(sugarplum_interval_join(interval) == 0, "join");
    work_interval_instance_t first = sugarplum_instance_alloc(interval), second = sugarplum_instance_alloc(interval);
    CHECK(first != NULL && second != NULL && first != second, "two instances: %p and %p", (void *)first, (void *)second);
    run_frame(first, 0);
    sugarplum_instance_free(first);
    run_frame(second, 0);
    sugarplum_instance_free(second);
    CHECK(sugarplum_interval_leave() == 0, "leave");
    CHECK(forwarded == 0 && errno == 42, "%d calls of the system for our interval, errno %d", forwarded, errno);

    // Other types fail as before, and so does any other error.
    const uint32_t others[] = {0, 1, 0x20000001, 0x30000000, 0x30000003, 0x40000001};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        interval = NULL;
        CHECK(sugarplum_interval_create(&interval, others[i]) == -1 && errno == ENOSYS && interval == NULL, "flags %#x were answered", others[i]);
    }
    interval_error = EINVAL;
    CHECK(sugarplum_interval_create(&interval, SCROLLING_INTERVAL) == -1 && errno == EINVAL && interval == NULL, "another error was replaced");
    interval_error = ENOSYS;
    CHECK(sugarplum_interval_create(NULL, SCROLLING_INTERVAL) == -1 && errno == ENOSYS, "no place for the interval");

    // With a system that has them, every call goes there.
    interval_error = 0;
    CHECK(sugarplum_interval_create(&interval, SCROLLING_INTERVAL) == 0 && (void *)interval == their_interval, "the system's own interval");
    CHECK(sugarplum_interval_join(interval) == 11, "the system's join");
    work_interval_instance_t theirs = sugarplum_instance_alloc(interval);
    CHECK((void *)theirs == their_instance, "the system's own instance");
    run_frame(theirs, 12);
    sugarplum_instance_free(theirs);
    CHECK(forwarded == 10, "%d of 10 calls reached the system", forwarded);
    run_frame(NULL, -1);
    CHECK(forwarded == 17, "a missing instance is not ours");
}

static void *leave_on_a_thread_that_did_not_join(void *unused) {
    CHECK(sugarplum_interval_leave() == -1 && errno == ENOSYS, "another thread left our interval");
    return unused;
}

static void test_leave(void) {
    work_interval_t ours = NULL;
    leave_calls = 0;
    interval_error = ENOSYS;
    CHECK(sugarplum_interval_leave() == -1 && errno == ENOSYS, "a thread in no interval left one");
    CHECK(sugarplum_interval_create(&ours, SCROLLING_INTERVAL) == 0 && sugarplum_interval_join(ours) == 0, "join");
    pthread_t thread;
    CHECK(pthread_create(&thread, NULL, leave_on_a_thread_that_did_not_join, NULL) == 0 && pthread_join(thread, NULL) == 0, "thread");
    errno = 42;
    CHECK(sugarplum_interval_leave() == 0 && errno == 42, "leave: errno %d", errno);
    CHECK(sugarplum_interval_leave() == -1 && errno == ENOSYS, "a thread left twice");
    // Another error is not ours to hide, and leaves the thread where it is.
    CHECK(sugarplum_interval_join(ours) == 0, "join again");
    interval_error = EINVAL;
    CHECK(sugarplum_interval_leave() == -1 && errno == EINVAL, "another error was replaced");
    interval_error = ENOSYS;
    CHECK(sugarplum_interval_join((work_interval_t)(void *)&interval_error) == -1, "an interval that nobody knows");
    CHECK(sugarplum_interval_leave() == 0, "leave after a join that failed");
    CHECK(leave_calls == 6, "%d of 6 calls reached the system", leave_calls);
    // A thread that joined another interval since then is not in ours.
    CHECK(sugarplum_interval_join(ours) == 0, "join a third time");
    joined_result = 0;
    CHECK(sugarplum_interval_join((work_interval_t)(void *)their_interval) == 0, "the system's interval after ours");
    CHECK(sugarplum_interval_leave() == -1 && errno == ENOSYS, "a thread in the system's interval left ours");
    interval_error = 0;
    CHECK(sugarplum_interval_leave() == 0, "the system's leave");
}

static void test_timer(void) {
    // A timer that cannot be armed either way says nothing about the trap.
    arm_result = KERN_INVALID_ARGUMENT;
    CHECK(arm_with_leeway(1, 1, 2, 3) == KERN_FAILURE && leeway_calls == 1 && arm_calls == 1, "a timer that is none");
    // Nor does one that is armed: the plain one is not used.
    arm_result = leeway_result = KERN_SUCCESS;
    CHECK(arm_with_leeway(7, 1, 1000, 5) == KERN_SUCCESS && leeway_calls == 2 && arm_calls == 1, "the system's own");
    CHECK(armed[0] == 7 && armed[1] == 1000 && armed[2] == 1 && armed[3] == 5, "the arguments of the system's own");
    leeway_result = KERN_FAILURE;
    CHECK(arm_with_leeway(8, 1, 2000, 0) == KERN_SUCCESS && leeway_calls == 3 && arm_calls == 2, "without the trap");
    CHECK(armed[0] == 8 && armed[1] == 2000, "the plain timer: port %llu, time %llu", armed[0], armed[1]);
    // From now on only the plain one is asked, and its errors count.
    CHECK(arm_with_leeway(9, 1, 3000, 0) == KERN_SUCCESS && leeway_calls == 3 && arm_calls == 3 && armed[1] == 3000, "the second frame");
    arm_result = KERN_INVALID_NAME;
    CHECK(arm_with_leeway(9, 1, 3000, 0) == KERN_INVALID_NAME && leeway_calls == 3, "an error of the plain timer");
}

static void test_guarded_writes(void) {
    const uint64_t guard = 42;
    struct iovec parts[] = {{.iov_base = "gh", .iov_len = 2}, {.iov_base = "i", .iov_len = 1}};
    int fd = open("guarded", O_RDWR | O_CREAT | O_EXCL, 0600);
    CHECK(fd >= 0, "a file to write to");

    // A system that has the calls answers itself, also with its errors, and nothing is written in its place.
    guarded_error = 0;
    CHECK(sugarplum_guarded_write(fd, &guard, "abc", 3) == 77, "the system's write");
    CHECK(sugarplum_guarded_pwrite(fd, &guard, "abc", 3, 0) == 77, "the system's pwrite");
    CHECK(sugarplum_guarded_writev(fd, &guard, parts, 2) == 77, "the system's writev");
    guarded_error = EPERM;
    CHECK(sugarplum_guarded_write(fd, &guard, "abc", 3) == -1 && errno == EPERM, "the error of the system's write");
    CHECK(sugarplum_guarded_pwrite(fd, &guard, "abc", 3, 0) == -1 && errno == EPERM, "the error of the system's pwrite");
    CHECK(sugarplum_guarded_writev(fd, &guard, parts, 2) == -1 && errno == EPERM, "the error of the system's writev");
    struct stat file;
    CHECK(fstat(fd, &file) == 0 && file.st_size == 0 && guarded_calls == 6, "%lld bytes written past the system", file.st_size);

    // Without them each is asked once, and the plain calls write, each at its own place.
    guarded_error = ENOSYS;
    errno = EDOM;
    CHECK(sugarplum_guarded_write(fd, &guard, "abcdef", 6) == 6 && errno == EDOM, "write");
    CHECK(sugarplum_guarded_pwrite(fd, &guard, "XY", 2, 1) == 2 && errno == EDOM, "pwrite");
    CHECK(sugarplum_guarded_writev(fd, &guard, parts, 2) == 3 && errno == EDOM, "writev");
    CHECK(guarded_calls == 9, "%d of 9 calls reached the system", guarded_calls);
    CHECK(sugarplum_guarded_write(fd, &guard, "j", 1) == 1, "a second write");
    CHECK(sugarplum_guarded_pwrite(fd, &guard, "Z", 1, 3) == 1, "a second pwrite");
    CHECK(sugarplum_guarded_writev(fd, &guard, parts, 1) == 2 && errno == EDOM, "a second writev");
    CHECK(guarded_calls == 9, "a missing call was asked again");
    char text[32] = "";
    CHECK(pread(fd, text, sizeof(text) - 1, 0) == 12 && strcmp(text, "aXYZefghijgh") == 0, "the file has %s", text);

    // The errors of the plain calls count, and a guard is needed also where nothing keeps it.
    CHECK(sugarplum_guarded_write(fd, NULL, "k", 1) == -1 && errno == EFAULT, "write without a guard");
    CHECK(sugarplum_guarded_pwrite(fd, NULL, "k", 1, 0) == -1 && errno == EFAULT, "pwrite without a guard");
    CHECK(sugarplum_guarded_writev(fd, NULL, parts, 1) == -1 && errno == EFAULT, "writev without a guard");
    CHECK(close(fd) == 0, "close");
    CHECK(sugarplum_guarded_pwrite(fd, &guard, "k", 1, 0) == -1 && errno == EBADF, "a file that is closed");
}

int main(int argc, char **argv) {
    CHECK(argc == 2 && chdir(argv[1]) == 0, "usage: system_gaps_test EMPTY-DIRECTORY");
    CHECK(getuid() != 0, "root may do everything, so run it as a user");
    test_times();
    test_accessx();
    test_setattrlist();
    test_work_intervals();
    test_leave();
    test_timer();
    test_guarded_writes();
    puts("system gaps: ok");
    return 0;
}
