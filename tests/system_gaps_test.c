// Tests src/system_gaps.c on the Mac, which has what Darling lacks: the library's answers are compared with the system's own.
// `just test` builds and runs it. It writes only in the empty directory that it is given.
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/attr.h>
#include <sys/stat.h>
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

#define accessx_np fake_accessx
#define setattrlist fake_setattrlist
#define NXKeyRepeatThreshold fake_time
#define NXKeyRepeatInterval fake_time
#define NXClickTime fake_time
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

int main(int argc, char **argv) {
    CHECK(argc == 2 && chdir(argv[1]) == 0, "usage: system_gaps_test EMPTY-DIRECTORY");
    CHECK(getuid() != 0, "root may do everything, so run it as a user");
    test_times();
    test_accessx();
    test_setattrlist();
    puts("system gaps: ok");
    return 0;
}
