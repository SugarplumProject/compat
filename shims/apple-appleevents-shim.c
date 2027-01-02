// libapple-appleevents-shim.dylib, inserted into Big Sur's appleeventsd: tells it that no process is sandboxed.
//
// The daemon tells an app the port of another one, so that it can send it an Apple event. It tells a sandboxed app nothing without an
// entitlement, and the receiver asks the daemon about the sender too. Darling enforces no sandbox, but answers every question about it
// with 1, which means sandboxed (see could_not_ask() in src/preference_access.c). The answer of that library, -1 for "could not ask",
// does not help here: the daemon then assumes a sandbox.
//
// Only for this daemon. In an app, "not sandboxed" would change how CoreFoundation reads preferences.
//
// Remove this once Darling answers the question (SugarplumProject/sugarplum#292).
#include <bsm/libbsm.h>
#include <stdint.h>
#include <sys/types.h>

// Private, in libsystem_sandbox: 0 if the process may do the operation, or is not sandboxed if there is no operation.
extern int sandbox_check(pid_t pid, const char *operation, int type, ...);
extern int sandbox_check_by_audit_token(audit_token_t token, const char *operation, int type, ...);

static int allow(__unused pid_t pid, __unused const char *operation, __unused int type, ...) { return 0; }

static int allow_by_audit_token(__unused audit_token_t token, __unused const char *operation, __unused int type, ...) {
    return 0;
}

__attribute__((used)) static const struct {
    const void *replacement;
    const void *replacee;
} interpose_sandbox_checks[] __attribute__((section("__DATA,__interpose"))) = {
    {(const void *)(uintptr_t)&allow, (const void *)(uintptr_t)&sandbox_check},
    {(const void *)(uintptr_t)&allow_by_audit_token, (const void *)(uintptr_t)&sandbox_check_by_audit_token},
};
