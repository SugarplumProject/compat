// Inserted into Apple's launchservicesd and lsd by the scripts that start them in
// Sugarplum's system image (runtime/image/apple-launchservicesd.sh and apple-db.sh).
// darlingserver stamps every audit token with audit session 0, while
// getaudit_addr in the same prefix reports session 100000. The daemon takes a
// session id from each place and aborts when they disagree. It also sends the
// daemon's asynchronous replies, which Darling drops, shares its information page,
// allows com.apple.runningboard mach-lookup if sugarplum-runningboardd is installed,
// and traces requests.
#include <bsm/libbsm.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xpc/xpc.h>

extern int sandbox_check(pid_t pid, const char *operation, int type, ...);

// Apple's daemon logs its replies but not its requests, so log both, and note
// when the handler returns: a request with no reply shows up as a gap.
static void sugarplum_log(const char *what, const void *connection, xpc_object_t message) {
    char *text = message ? xpc_copy_description(message) : NULL;
    fprintf(stderr, "[lsd-trace] %s conn=%p %s\n", what, connection, text ? text : "");
    free(text);
}

static void sugarplum_set_event_handler(xpc_connection_t connection, xpc_handler_t handler) {
    xpc_connection_set_event_handler(connection, ^(xpc_object_t event) {
        sugarplum_log("rx", connection, event);
        handler(event);
        sugarplum_log("handled", connection, NULL);
    });
}

static void sugarplum_send_message(xpc_connection_t connection, xpc_object_t message) {
    // Direct harness launches lack an LS front reservation. Big Sur strips
    // this transient key from check-in requests, so supply it in the returned
    // process dictionary that HIApplication reads during registration.
    // Command 360 also returns process dictionaries, marked "cacheable".
    if (xpc_get_type(message) == XPC_TYPE_DICTIONARY &&
        !xpc_dictionary_get_value(message, "cacheable")) {
        xpc_object_t info = xpc_dictionary_get_value(message, "result");
        if (info && xpc_get_type(info) == XPC_TYPE_DICTIONARY &&
            xpc_dictionary_get_value(info, "LSASN")) {
            const char *type = xpc_dictionary_get_string(info, "ApplicationType");
            if (type && strcmp(type, "Foreground") == 0) {
                xpc_dictionary_set_bool(info, "LSWantsToComeForwardAtRegistrationTimeKey", true);
            }
        }
    }
    sugarplum_log("tx", connection, message);
    xpc_connection_send_message(connection, message);
}

static au_asid_t sugarplum_audit_token_to_asid(audit_token_t token) {
    au_asid_t asid = audit_token_to_asid(token);
    return asid == 0 ? 100000 : asid;
}

// Darling's xpc_dictionary_send_reply has an empty body, so replies sent with it
// never reach the client. Send them the way the daemon's other path does.
extern void xpc_dictionary_send_reply(xpc_object_t reply);
static void sugarplum_send_reply(xpc_object_t reply) {
    xpc_connection_t connection = xpc_dictionary_get_remote_connection(reply);
    sugarplum_log("send_reply", connection, reply);
    if (connection) {
        xpc_connection_send_message(connection, reply);
    }
}

// The daemon shares a view of its information page that it can only read itself.
// macOS shares such a region read-only, but Darling's xpc_shmem_create asks for
// write access too, is refused, and returns NULL. The apps then got no page and
// asked again for everything in it. Remove this once Darling shares it
// (`INFO readonly-create shared` in `just vm-test memory-entry`).
extern xpc_object_t xpc_shmem_create_readonly(const void *region, size_t length);
static xpc_object_t sugarplum_shmem_create(void *region, size_t length) {
    xpc_object_t page = xpc_shmem_create(region, length);
    return page ? page : xpc_shmem_create_readonly(region, length);
}

static int sugarplum_sandbox_check(pid_t pid, const char *operation, int type, ...) {
    if ((type & 0xff) == 0) {
        return sandbox_check(pid, operation, type);
    }
    va_list ap;
    va_start(ap, type);
    if (pid == getpid() && operation && strcmp(operation, "mach-lookup") == 0 &&
        (type & 0xff) == 2) {
        const char *svc = va_arg(ap, const char *);
        va_end(ap);
        if (svc && strcmp(svc, "com.apple.runningboard") == 0 &&
            access("/usr/local/libexec/sugarplum-runningboardd", X_OK) == 0) {
            fprintf(stderr, "[lsd-trace] sandbox_check pid=%d op=mach-lookup(%s) -> 0\n",
                    pid, svc);
            return 0;
        }
        return sandbox_check(pid, operation, type, svc);
    }
    uintptr_t arg = va_arg(ap, uintptr_t);
    va_end(ap);
    return sandbox_check(pid, operation, type, arg);
}

__attribute__((used, section("__DATA,__interpose")))
static const struct { const void *replacement, *original; } interpose[] = {
    {(const void *)sugarplum_set_event_handler, (const void *)xpc_connection_set_event_handler},
    {(const void *)sugarplum_send_reply, (const void *)xpc_dictionary_send_reply},
    {(const void *)sugarplum_send_message, (const void *)xpc_connection_send_message},
    {(const void *)sugarplum_audit_token_to_asid, (const void *)audit_token_to_asid},
    {(const void *)sugarplum_shmem_create, (const void *)xpc_shmem_create},
    {(const void *)sugarplum_sandbox_check, (const void *)sandbox_check},
};
