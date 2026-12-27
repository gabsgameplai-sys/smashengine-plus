// cemu_probe.h: the C ABI between Cemu (branch `probes`, src/Cafe/HW/Espresso/Debugger/Probe.h)
// and a probe library loaded through the CEMU_PROBE environment variable. Keep the two in sync;
// Cemu passes CEMU_PROBE_ABI in host->abi and the probe refuses a mismatch.
//
// Everything is called on the PPC emulation thread (Cemu forces single-core CPU emulation while a
// probe is loaded), so a hook sees a stopped, consistent guest.
#pragma once
#include <stdint.h>

#define CEMU_PROBE_ABI 1

typedef struct cemu_probe_cpu cemu_probe_cpu; // opaque

typedef struct cemu_probe_host {
    uint32_t abi;
    uint8_t *membase;                                      // guest address 0; guest data is big-endian
    int  (*add_hook)(uint32_t addr);                       // trap at a guest instruction, 0 = ok
    int  (*remove_hook)(uint32_t addr);
    void (*invalidate_code)(uint32_t addr, uint32_t size); // after writing guest code
    void (*quit)(int exit_code);                           // flush stdio and end the process
    uint32_t (*get_gpr)(cemu_probe_cpu *cpu, int i);
    void (*set_gpr)(cemu_probe_cpu *cpu, int i, uint32_t v);
    double (*get_fpr)(cemu_probe_cpu *cpu, int i);         // ps0
    void (*set_fpr)(cemu_probe_cpu *cpu, int i, double v);
    uint32_t (*get_spr)(cemu_probe_cpu *cpu, int which);   // CEMU_PROBE_SPR_*
    void (*set_spr)(cemu_probe_cpu *cpu, int which, uint32_t v);
    uint32_t (*current_thread)(void);                      // guest OSThread*
    int (*core_index)(cemu_probe_cpu *cpu);
    // calls cb for every symbol Cemu knows (module symtabs, exports); returns the count
    int (*for_each_symbol)(void (*cb)(uint32_t addr, const char *lib, const char *name, void *ctx), void *ctx);
} cemu_probe_host;

enum { CEMU_PROBE_SPR_PC = 0, CEMU_PROBE_SPR_LR = 1, CEMU_PROBE_SPR_CTR = 2 };

// Exported by the probe library (only cemu_probe_init is required):
//   int  cemu_probe_init(const cemu_probe_host *host, const char *args);   // CEMU_PROBE_ARGS
//   void cemu_probe_module_loaded(const char *name, uint32_t text, uint32_t text_size,
//                                 uint32_t data, uint32_t data_size, uint32_t crc);
//   int  cemu_probe_hook(uint32_t addr, cemu_probe_cpu *cpu);   // 1 = probe set PC, skip insn
//   void cemu_probe_vpad(int channel, uint8_t *vpad_status);   // after each VPADRead sample
