// harness.cpp: runs shader_main() (glsl2c.py output) per vertex. stdin: "CB i w0 w1 ..." (hex words; the rest of the buffer is zeroed), "A loc f f f f"
// (attributes held for every vertex), "X v i" (gl_VertexIndex and gl_InstanceIndex from here on), then "V loc f f f f" lines, one vertex per "E"
// line. stdout: one line per vertex: gl_Position and out_attr0..7. Several draws may follow each other on one stream (fxdrawdiff.py world).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "glslrt.h"
uint32_t CB[32][16384];
vec4 in_attr0, in_attr1, in_attr2, in_attr3, in_attr4, in_attr5, in_attr6, in_attr7, in_attr8, in_attr9, in_attr10, in_attr11, in_attr12, in_attr13, in_attr14, in_attr15;
vec4 out_attr0, out_attr1, out_attr2, out_attr3, out_attr4, out_attr5, out_attr6, out_attr7, out_attr8, out_attr9, out_attr10, out_attr11, out_attr12, out_attr13, out_attr14, out_attr15;
vec4 gl_Position;
int gl_VertexIndex, gl_InstanceIndex;
static int cb_len[32];
void shader_main();
static vec4 *in_of(int k) { vec4 *a[] = { &in_attr0, &in_attr1, &in_attr2, &in_attr3, &in_attr4, &in_attr5, &in_attr6, &in_attr7, &in_attr8, &in_attr9, &in_attr10, &in_attr11, &in_attr12, &in_attr13, &in_attr14, &in_attr15 }; return a[k]; }
int main()
{
    static char line[1 << 20];
    vec4 base[16], cur[16];
    while (fgets(line, sizeof line, stdin)) {
        if (line[0] == 'C') {
            char *p = line + 3;
            int i = (int)strtol(p, &p, 10);
            int k = 0;
            while (*p && k < 16384) {
                char *e;
                unsigned long v = strtoul(p, &e, 16);
                if (e == p) break;
                CB[i][k++] = (uint32_t)v;
                p = e;
            }
            for (int z = k; z < cb_len[i]; z++) CB[i][z] = 0;
            cb_len[i] = k;
        } else if (line[0] == 'A' || line[0] == 'V') {
            int loc;
            float x, y, z, w;
            if (sscanf(line + 2, "%d %f %f %f %f", &loc, &x, &y, &z, &w) != 5 || loc < 0 || loc > 15) continue;
            (line[0] == 'A' ? base : cur)[loc] = vec4(x, y, z, w);
            if (line[0] == 'A') cur[loc] = base[loc];
        } else if (line[0] == 'X') {
            sscanf(line + 2, "%d %d", &gl_VertexIndex, &gl_InstanceIndex);
        } else if (line[0] == 'E') {
            for (int k = 0; k < 16; k++) *in_of(k) = cur[k];
            shader_main();
            printf("P %g %g %g %g", gl_Position.x, gl_Position.y, gl_Position.z, gl_Position.w); { vec4 *o[] = { &out_attr0, &out_attr1, &out_attr2, &out_attr3, &out_attr4, &out_attr5, &out_attr6, &out_attr7 }; for (int k = 0; k < 8; k++) printf(" | %g %g %g %g", o[k]->x, o[k]->y, o[k]->z, o[k]->w); } printf("\n");
            for (int k = 0; k < 16; k++) cur[k] = base[k];
        } else if (line[0] == 'F') {
            fflush(stdout);
        }
    }
    return 0;
}
