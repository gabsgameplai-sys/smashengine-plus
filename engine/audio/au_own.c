// au_own.c — the live audio state's owner check (au_own.h).
#include "au_own.h"

#include <stddef.h>

_Thread_local bool au_own_away_;
static AuOwnTake s_take;

void au_own_set_hook(AuOwnTake take) { s_take = take; }
void au_own_set_away(bool away) { au_own_away_ = away; }

void au_own_take_slow(const char *who)
{
    if (s_take) s_take(who);
    else au_own_away_ = false;
}
