// ssb64tool — inspect SSB64 ROM data through the engine's loader.
//   ssb64tool ROM file ID           load a file, print its size and first bytes
//   ssb64tool ROM attr FILE_ID OFF  print FTAttributes at OFF in FILE_ID
//   ssb64tool ROM dump ID           hex dump of a loaded file
//   ssb64tool ROM motions [KIND]    every motion clip of a fighter kind (Mario by default)
//   ssb64tool ROM loadall           load every file in the table (loader smoke test)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gen/ssb64_data.h"
#include "ssb64_rom.h"
#include "ssb64_anim.h"
#include "ssb64_skel.h"
#include "gen/ssb64_tables.h"

static void print_attr(const uint8_t *a)
{
    printf("size %.9g  traction %.9g  walk_speed_mul %.9g\n", FTAttributes_size(a), FTAttributes_traction(a),
           FTAttributes_walk_speed_mul(a));
    printf("dash_speed %.9g  dash_decel %.9g  run_speed %.9g\n", FTAttributes_dash_speed(a),
           FTAttributes_dash_decel(a), FTAttributes_run_speed(a));
    printf("jump_vel_x %.9g  jump_height_mul %.9g  jump_height_base %.9g  jumps_max %d\n",
           FTAttributes_jump_vel_x(a), FTAttributes_jump_height_mul(a), FTAttributes_jump_height_base(a),
           FTAttributes_jumps_max(a));
    printf("air_accel %.9g  air_speed_max_x %.9g  air_friction %.9g\n", FTAttributes_air_accel(a),
           FTAttributes_air_speed_max_x(a), FTAttributes_air_friction(a));
    printf("gravity %.9g  tvel_base %.9g  tvel_fast %.9g  weight %.9g\n", FTAttributes_gravity(a),
           FTAttributes_tvel_base(a), FTAttributes_tvel_fast(a), FTAttributes_weight(a));
    printf("map_coll top %.9g center %.9g bottom %.9g width %.9g\n", FTAttributes_map_coll_top(a),
           FTAttributes_map_coll_center(a), FTAttributes_map_coll_bottom(a), FTAttributes_map_coll_width(a));
}

int main(int argc, char **argv)
{
    char err[256];
    if (argc < 3) {
        fputs("usage: ssb64tool ROM (file ID | attr FILE_ID OFFSET | loadall)\n", stderr);
        return 2;
    }
    if (ssb64_rom_open(argv[1], err, sizeof err)) { fprintf(stderr, "ssb64tool: %s\n", err); return 1; }

    if (!strcmp(argv[2], "file") && argc == 4) {
        uint32_t id = (uint32_t)strtoul(argv[3], NULL, 0);
        vaddr32 v = ssb64_file_load(id);
        if (!v) return 1;
        const uint8_t *p = ssb64_ptr(v);
        printf("file %u at %08x, %u bytes:", id, v, ssb64_file_size(id));
        for (int i = 0; i < 32; i++) printf("%s%02x", i % 4 ? "" : " ", p[i]);
        putchar('\n');
    } else if (!strcmp(argv[2], "dump") && argc == 4) {
        uint32_t id = (uint32_t)strtoul(argv[3], NULL, 0);
        vaddr32 v = ssb64_file_load(id);
        if (!v) return 1;
        const uint8_t *p = ssb64_ptr(v);
        uint32_t n = ssb64_file_size(id);
        for (uint32_t o = 0; o < n; o += 4) printf("%s%02x%02x%02x%02x%s", o % 32 ? "" : "", p[o], p[o + 1], p[o + 2],
                                                   p[o + 3], o % 32 == 28 ? "\n" : " ");
        putchar('\n');
    } else if (!strcmp(argv[2], "attr") && argc == 5) {
        vaddr32 v = ssb64_file_load((uint32_t)strtoul(argv[3], NULL, 0));
        if (!v) return 1;
        print_attr(ssb64_ptr(v + (uint32_t)strtoul(argv[4], NULL, 0)));
    } else if (!strcmp(argv[2], "motions") && (argc == 3 || argc == 4)) {
        // A fighter's motion table (Mario by default): clip length / loop for each motion with an
        // animation, and the joints whose translation follows a TraI curve (baked, sampled tracks).
        int kind = argc == 4 ? atoi(argv[3]) : 0;
        if (kind < 0 || kind >= (int)(sizeof kSSB64Chars / sizeof kSSB64Chars[0])) { fputs("bad kind\n", stderr); return 2; }
        const SSB64CharDesc *cd = &kSSB64Chars[kind];
        SSB64Skel skel;
        ssb64_skel_build(&skel, NULL, ssb64_file_load(cd->main_file) + cd->attr_off, cd->motions, cd->nmotions);
        for (int m = 0; m < cd->nmotions; m++) {
            const SSB64MotionDesc *d = &cd->motions[m];
            if (!d->anim_file || (d->flags & SSB64_ANIM_SHIELDPOSE)) continue;
            int ns = ssb64_skel_stream_count(&skel, d->flags);
            const Clip *c = (d->flags & SSB64_ANIM_ANIMJOINT) ? ssb64_clip_load_animjoint(d->anim_file, ns)
                                                              : ssb64_clip_load(d->anim_file, ns);
            if (!c) continue;
            const AnimTrack *tz = anim_find_track(c, 0, SM_CH_TRA_Z);
            printf("%s motion %3d%s file 0x%03X len %6.1f %s loop@%5.1f tracks %3u transn_z %s", cd->name, m,
                   (d->flags & SSB64_ANIM_ANIMJOINT) ? "e" : " ", d->anim_file, c->length, c->loops ? "loops" : "     ", c->loop_start, c->ntracks, tz ? "yes" : "no ");
            for (u16 i = 0; i < c->ntracks; i++)
                if (c->tracks[i].form == SM_TRACK_SAMPLED && c->tracks[i].channel == SM_CH_TRA_X)
                    printf(" trai:%u", c->tracks[i].joint);
            putchar('\n');
        }
    } else if (!strcmp(argv[2], "loadall")) {
        unsigned ok = 0;
        for (uint32_t id = 0; id < lLBRelocTableFilesNum; id++) ok += ssb64_file_load(id) != 0;
        printf("loaded %u/%u files\n", ok, lLBRelocTableFilesNum);
        return ok == lLBRelocTableFilesNum ? 0 : 1;
    } else {
        fputs("bad arguments\n", stderr);
        return 2;
    }
    return 0;
}
