// libapple-cvms-shim.dylib, inserted into Big Sur's CVMServer and CVMCompiler, which compile the programs of OpenCL for the apps:
// answers the two questions that Darling has no answer for.
//
//   - Both put themselves into a sandbox as they start, and exit without a word if they cannot. Darling has no sandbox, and does not
//     know their profiles. So they are told that it worked.
//   - What was compiled has an ad hoc signature from the compiler. CVMServer tells the kernel its hash, or the kernel of a Mac would not
//     let an app run the code. It does so through the IOKit service AppleMobileFileIntegrity. Without that service the app gets the error
//     CVMS_ERROR_CODESIGN_ERROR instead of its program. Darling runs code with any signature or none, so there is nobody to tell.
//
// The real IOKit is asked for the service first. Remove each part once Darling has an answer of its own, and the library with the
// last of them (SugarplumProject/sugarplum#282).
#include <IOKit/IOKitLib.h>
#include <sandbox.h>
#include <stdbool.h>
#include <stdint.h>

// sandbox_init is deprecated, but Apple's programs still call it.
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

// Our service, and the connection to it. No port has this number: their names count up from the bottom.
static const io_object_t trust_service = 0x7ffffff0;
// The one call of CVMServer. Its input is the hash, and it gets no output.
static const uint32_t trust_hash = 3;

static int enter_sandbox(__unused const char *profile, __unused uint64_t flags, char **error) {
    if (error)
        *error = NULL;
    return 0;
}

static bool wants_trust_service(CFDictionaryRef matching) {
    CFTypeRef class = matching ? CFDictionaryGetValue(matching, CFSTR(kIOProviderClassKey)) : NULL;
    return class && CFEqual(class, CFSTR("AppleMobileFileIntegrity"));
}

static io_service_t get_matching_service(mach_port_t main_port, CFDictionaryRef matching) {
    // Before the call, which releases the dictionary.
    bool ours = wants_trust_service(matching);
    io_service_t service = IOServiceGetMatchingService(main_port, matching);
    return service == IO_OBJECT_NULL && ours ? trust_service : service;
}

static kern_return_t open_service(io_service_t service, task_port_t task, uint32_t type, io_connect_t *connection) {
    if (service != trust_service)
        return IOServiceOpen(service, task, type, connection);
    *connection = trust_service;
    return kIOReturnSuccess;
}

static kern_return_t call_method(mach_port_t connection, uint32_t selector, const uint64_t *input, uint32_t input_count,
                                 const void *input_struct, size_t input_struct_size, uint64_t *output, uint32_t *output_count,
                                 void *output_struct, size_t *output_struct_size) {
    if (connection != trust_service)
        return IOConnectCallMethod(connection, selector, input, input_count, input_struct, input_struct_size, output, output_count,
                                   output_struct, output_struct_size);
    return selector == trust_hash ? kIOReturnSuccess : kIOReturnUnsupported;
}

static kern_return_t close_service(io_connect_t connection) {
    return connection == trust_service ? kIOReturnSuccess : IOServiceClose(connection);
}

static kern_return_t release_object(io_object_t object) {
    return object == trust_service ? kIOReturnSuccess : IOObjectRelease(object);
}

__attribute__((used, section("__DATA,__interpose")))
static const struct { const void *replacement, *original; } interpose[] = {
    {(const void *)enter_sandbox, (const void *)sandbox_init},
    {(const void *)get_matching_service, (const void *)IOServiceGetMatchingService},
    {(const void *)open_service, (const void *)IOServiceOpen},
    {(const void *)call_method, (const void *)IOConnectCallMethod},
    {(const void *)close_service, (const void *)IOServiceClose},
    {(const void *)release_object, (const void *)IOObjectRelease},
};
