// sm_lock.c — see sm_lock.h.
#include "sm_lock.h"

static SmLockFn s_fn;
static void *s_user;

void sm_lock_install(SmLockFn fn, void *user)
{
    s_fn = fn;
    s_user = user;
}

void sm_lock(s32 domain)
{
    if (s_fn) s_fn(s_user, domain, SM_LOCK_OP_LOCK);
}

void sm_unlock(s32 domain)
{
    if (s_fn) s_fn(s_user, domain, SM_LOCK_OP_UNLOCK);
}

bool sm_trylock(s32 domain) { return s_fn ? s_fn(s_user, domain, SM_LOCK_OP_TRY) : true; }

