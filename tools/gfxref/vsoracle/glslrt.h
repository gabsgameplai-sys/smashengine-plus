// glslrt.h: the GLSL built-ins the decompiled shaders use, for evaluating them on the CPU (research scratch)
#include <cmath>
#include <cstdint>
#include <cstring>
typedef uint32_t uint;
struct vec4 { float x, y, z, w; vec4() : x(0), y(0), z(0), w(0) {} vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {} };
struct uvec2 { uint32_t x, y; };
extern uint32_t CB[32][16384];
extern vec4 in_attr0, in_attr1, in_attr2, in_attr3, in_attr4, in_attr5, in_attr6, in_attr7, in_attr8, in_attr9, in_attr10, in_attr11, in_attr12, in_attr13, in_attr14, in_attr15;
extern vec4 out_attr0, out_attr1, out_attr2, out_attr3, out_attr4, out_attr5, out_attr6, out_attr7, out_attr8, out_attr9, out_attr10, out_attr11, out_attr12, out_attr13, out_attr14, out_attr15;
extern vec4 gl_Position;
extern int gl_VertexIndex, gl_InstanceIndex;
static inline float uintBitsToFloat(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline float intBitsToFloat(int32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline uint32_t floatBitsToUint(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static inline int32_t floatBitsToInt(float f) { int32_t u; memcpy(&u, &f, 4); return u; }
static inline float clamp(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline int32_t clamp(int32_t x, int32_t a, int32_t b) { return x < a ? a : x > b ? b : x; }
static inline uint32_t clamp(uint32_t x, uint32_t a, uint32_t b) { return x < a ? a : x > b ? b : x; }
static inline float inversesqrt(float x) { return 1.0f / sqrtf(x); }
static inline float fract(float x) { return x - floorf(x); }
static inline bool isnan_(float x) { return std::isnan(x); }
#define isnan isnan_
static inline uint32_t bitfieldExtract(uint32_t v, int off, int bits) { return bits == 0 ? 0 : bits >= 32 ? v >> off : (v >> off) & ((1u << bits) - 1u); }
static inline int32_t bitfieldExtract(int32_t v, int off, int bits) { if (bits == 0) return 0; int32_t r = (int32_t)((uint32_t)v << (32 - off - bits)); return r >> (32 - bits); }
static inline uint32_t bitfieldInsert(uint32_t b, uint32_t ins, int off, int bits) { uint32_t m = (bits >= 32 ? ~0u : ((1u << bits) - 1u)) << off; return (b & ~m) | ((ins << off) & m); }
static inline int32_t bitfieldInsert(int32_t b, int32_t ins, int off, int bits) { return (int32_t)bitfieldInsert((uint32_t)b, (uint32_t)ins, off, bits); }
using std::fma; using std::fmin; using std::abs; using std::floor; using std::trunc; using std::sin; using std::cos; using std::sqrt; using std::log2; using std::exp2;
static inline float min(float a, float b) { return fminf(a, b); }
static inline float max(float a, float b) { return fmaxf(a, b); }
