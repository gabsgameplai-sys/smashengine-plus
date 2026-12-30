// smimg.h — stb_image's file calls for a picture that may be loose or in a pack (sm_filepack.h: a shipped bundle keeps the WEEB
// TRASH theme's photos and cut-out masks in data_night/themes/weeb_trash/media.smpack). Include after "stb_image.h". The same pixels as
// stbi_load / stbi_info on the loose file: the bytes are the file's, decoded from memory. Thread-safe (the loaders decode on
// worker threads). Free the pixels with stbi_image_free as ever.
#pragma once
#include <stdlib.h>

#include "sm_filepack.h"

static inline unsigned char *smimg_load(const char *path, int *w, int *h, int *n, int want)
{
    size_t len = 0;
    unsigned char *b = smfile_read(path, &len);
    unsigned char *px = b && len <= 0x7fffffff ? stbi_load_from_memory(b, (int)len, w, h, n, want) : NULL;
    free(b);
    return px;
}

static inline int smimg_info(const char *path, int *w, int *h, int *n)
{
    size_t len = 0;
    unsigned char *b = smfile_read(path, &len);
    const int ok = b && len <= 0x7fffffff ? stbi_info_from_memory(b, (int)len, w, h, n) : 0;
    free(b);
    return ok;
}
