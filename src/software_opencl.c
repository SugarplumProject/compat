// libsugarplum-software-opencl.dylib, inserted with DYLD_INSERT_LIBRARIES into apps: makes Apple's OpenCL compile its kernels
// inside the app, so that CoreImage's CPU renderer works. CoreUI draws the accent colour of active buttons with it.
//
// Normally the client library, libCoreVMClient, has the daemon CVMServer compile them. The daemon needs shared memory over XPC,
// which Darling lacked until December 2026. Nobody has tried it since (SugarplumProject/sugarplum#282). The macOS installer has
// no daemon either: there the client loads a variant of itself that compiles in the process, libCoreVMClient.mono. Two environment variables select it.
//
// They cannot simply be set: about 50 frameworks, AppKit among them, read the first one and would behave as in the installer.
// So getenv says that they are set only to the libraries that take part in the compiling.
//
// It is for Darling only. Remove it once CVMServer runs.
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The libraries that see the variables: a folder of the path, and the end of it. A path can lead through the framework's links
// (Libraries, Versions/Current) or not, so what is between the two does not count.
static const struct {
    const char *folder;
    const char *file;
} readers[] = {
    {"/OpenGL.framework/", "/libCoreVMClient.dylib"},
    // It asks again, and only makes the folder for the files that it writes (/private/var/db/CVMS) if they are set.
    {"/OpenGL.framework/", "/libCoreVMClient.mono.dylib"},
    {"/OpenCL.framework/", "/libcldcpuengine.dylib"},
    {"/CoreImage.framework/", "/CoreImage"},
};

static int is_reader(const void *address) {
    Dl_info image;
    if (dladdr(address, &image) == 0 || image.dli_fname == NULL)
        return 0;
    size_t length = strlen(image.dli_fname);
    for (size_t i = 0; i < sizeof(readers) / sizeof(readers[0]); i++) {
        size_t end = strlen(readers[i].file);
        if (length >= end && strcmp(image.dli_fname + length - end, readers[i].file) == 0 &&
            strstr(image.dli_fname, readers[i].folder) != NULL)
            return 1;
    }
    return 0;
}

// Called as early as the first initializers, so it allocates nothing. Any other name costs one comparison of characters.
static char *sugarplum_getenv(const char *name) {
    static char set[] = "1";
    if (name[0] == '_' && (strcmp(name, "__OSINSTALL_ENVIRONMENT") == 0 || strcmp(name, "__FORCE_BASESYSTEM_MONO") == 0) &&
        is_reader(__builtin_return_address(0)))
        return set;
    return getenv(name);
}

// build-overlays.sh checks that there is one.
__attribute__((used)) static const struct {
    const void *replacement;
    const void *replacee;
} interpose_getenv[] __attribute__((section("__DATA,__interpose"))) = {
    {(const void *)(uintptr_t)&sugarplum_getenv, (const void *)(uintptr_t)&getenv},
};
