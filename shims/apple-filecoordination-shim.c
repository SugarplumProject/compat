// libapple-filecoordination-shim.dylib, inserted into Big Sur's filecoordinationd: keeps the daemon alive without a disk
// arbitration session.
//
// Foundation's NSFileAccessArbiter asks for the volumes of the files that an app coordinates. It makes a session and releases
// it without a check, but Darling's diskarbitrationd does not understand Big Sur's DiskArbitration, which then returns no
// session, and CFRelease(NULL) ends the daemon. So Foundation gets an object here that it can release, and no disk for it,
// which it skips. The arbiter therefore knows no volumes.
//
// Only Foundation gets it. CoreFoundation watches the volumes too: it does without a session, but would use this one and crash.
//
// Remove this once DiskArbitration gets a session under Darling (SugarplumProject/sugarplum#105).
#include <CoreFoundation/CoreFoundation.h>
#include <DiskArbitration/DiskArbitration.h>
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>

// A path can lead through the framework's links or not, so what is between its folder and its file does not count.
static int is_foundation(const void *address) {
    static const char file[] = "/Foundation";
    Dl_info image;
    if (dladdr(address, &image) == 0 || image.dli_fname == NULL)
        return 0;
    size_t length = strlen(image.dli_fname);
    size_t end = sizeof(file) - 1;
    return length >= end && strcmp(image.dli_fname + length - end, file) == 0 &&
           strstr(image.dli_fname, "/Foundation.framework/") != NULL;
}

static DASessionRef session_create(CFAllocatorRef allocator) {
    DASessionRef session = DASessionCreate(allocator);
    if (session != NULL || !is_foundation(__builtin_return_address(0)))
        return session;
    return (DASessionRef)CFRetain(kCFNull);
}

static DADiskRef disk_create_from_volume_path(CFAllocatorRef allocator, DASessionRef session, CFURLRef path) {
    if ((CFTypeRef)session == (CFTypeRef)kCFNull)
        return NULL;
    return DADiskCreateFromVolumePath(allocator, session, path);
}

__attribute__((used)) static const struct {
    const void *replacement;
    const void *replacee;
} interpose_disk_arbitration[] __attribute__((section("__DATA,__interpose"))) = {
    {(const void *)(uintptr_t)&session_create, (const void *)(uintptr_t)&DASessionCreate},
    {(const void *)(uintptr_t)&disk_create_from_volume_path, (const void *)(uintptr_t)&DADiskCreateFromVolumePath},
};
