// gl_api.c — runtime GL entry points for platforms without direct GL 3.3 linkage (gl_api.h).
#include "gl_api.h"

#include <SDL3/SDL.h>

#ifdef SM_GL_DIRECT
bool gl_api_load(void) { return true; }
#else
#define SM_GL_DEFINE(name, type) type sm_##name;
SM_GL_FUNCS(SM_GL_DEFINE)
#undef SM_GL_DEFINE

bool gl_api_load(void)
{
    bool ok = true;
#define SM_GL_LOAD(name, type)                                              \
    sm_##name = (type)SDL_GL_GetProcAddress(#name);                         \
    if (!sm_##name) {                                                       \
        SDL_Log("gl: missing entry point %s", #name);                       \
        ok = false;                                                         \
    }
    SM_GL_FUNCS(SM_GL_LOAD)
#undef SM_GL_LOAD
    return ok;
}
#endif
