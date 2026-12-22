#ifndef NCS_H
#define NCS_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define NCS_OBJECT_INVALID UINT32_C(0x7f000000)

typedef struct NcsClosure NcsClosure;

typedef struct {
    char type;
    union {
        int32_t i;
        float f;
        uint32_t o;  // object or engine handle
        const char *s;
        float v[3];
        NcsClosure *a;
    };
} NcsValue;

typedef struct {
    void *user;
    // Return type then declared arguments, in source order. NULL for unknown ID.
    // x=void, i=int, f=float, o=object, s=string, v=vector, a=action,
    // e=effect, t=event, l=location, u=talent.
    const char *(*signature)(void *user, uint16_t id);
    // Arguments are borrowed. argc counts only supplied arguments. Set the union
    // member for result->type; a returned string is copied immediately on return.
    // A handler may run another script synchronously. Return false to fault.
    bool (*action)(void *user, uint32_t self, uint16_t id, const NcsValue *args,
                   uint8_t argc, NcsValue *result);
} NcsHost;

typedef struct {
    int32_t value;  // StartingConditional return, zero for void
    uint32_t steps, pc;  // pc is a byte offset including the NCS header
    const char *error;   // static message, NULL on success
} NcsResult;

// A zero limit selects one million instructions per invocation. Script bytes
// need only remain valid until ncs_run returns. The host controls recursion
// through ACTION; in-script calls use a separate, bounded VM return stack.
bool ncs_run(const NcsHost *host, const void *bytes, uint32_t size, uint32_t self,
             uint32_t limit, NcsResult *out);
bool ncs_resume(const NcsHost *host, const NcsClosure *closure, uint32_t self,
                uint32_t limit, NcsResult *out);

// Retain a borrowed action for delayed/queued execution. Snapshots can be run
// repeatedly; ncs_resume neither consumes nor mutates the caller's reference.
NcsClosure *ncs_retain(NcsClosure *closure);
void ncs_release(NcsClosure *closure);

// Visit captured engine handles (e,t,l,u), including repeated or zero values.
// For reclamation, scan queued commands only when no VM invocation is active.
void ncs_visit_handles(const NcsClosure *closure,
                       void (*visit)(void *user, char type, uint32_t handle), void *user);

// One self-contained, length-delimited record at the current stream position.
// No NULL marker. A successful load returns one owned reference; failure returns
// NULL. Records exceeding 8 MiB fail explicitly instead of truncating the state.
bool ncs_save(FILE *file, const NcsClosure *closure);
NcsClosure *ncs_load(FILE *file);

// Decode every instruction without executing it, including unreachable code.
// A non-NULL host also checks ACTION IDs and declared argument counts.
bool ncs_validate(const NcsHost *host, const void *bytes, uint32_t size, NcsResult *out);

#endif
