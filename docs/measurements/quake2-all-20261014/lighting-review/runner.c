#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include "cpu.h"
#include "qelf.h"

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    qsim_cpu *cpu = qsim_cpu_new(NULL);
    qsim_syms syms;
    uint32_t entry;
    if (!cpu || qsim_elf_load(cpu, argv[1], &entry) ||
        qsim_elf_symbols(argv[1], &syms)) return 2;
    qsim_cpu_reset(cpu, entry);
    cpu->x[2] = 0x13f00000;
    const qsim_sym *gp = qsim_syms_lookup(&syms, "__global_pointer$");
    if (gp) cpu->x[3] = gp->addr;
    int reason = qsim_run(cpu, UINT64_C(3000000000));
    const qsim_sym *symbol = qsim_syms_lookup(&syms, "review_result");
    uint32_t result[18] = {0};
    if (!symbol || symbol->size != sizeof(result) ||
        qsim_read(cpu, symbol->addr, result, sizeof(result))) return 2;
    printf("{\"run_reason\":%d,\"trap_cause\":%u,\"pc\":%u,"
           "\"instructions\":%" PRIu64 ",\"result\":[", reason,
           cpu->trap_cause, cpu->pc, cpu->instret);
    for (unsigned i=0;i<18;i++) printf("%s%u",i?",":"",result[i]);
    puts("]}");
    int passed = reason == QSIM_RUN_TRAP &&
        cpu->trap_cause == QSIM_CAUSE_BREAKPOINT &&
        result[0] == 0x514d4154 && result[1] == 6000 && result[2] == 0 && result[3] == 5;
    qsim_syms_free(&syms);
    qsim_cpu_free(cpu);
    return passed ? 0 : 1;
}
