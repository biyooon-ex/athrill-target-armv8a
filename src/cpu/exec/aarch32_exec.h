#ifndef ATHRILL_ARMV8A_AARCH32_EXEC_H
#define ATHRILL_ARMV8A_AARCH32_EXEC_H

#include "target_cpu.h"

/* The decoded instruction at the pc: *found is one of the decode cache, or single. next_pc is set. */
Std_ReturnType aarch32_fetch(TargetCoreType *core, Armv8aDecodedInsn32 *single, const Armv8aDecodedInsn32 **found);
Std_ReturnType aarch32_execute(TargetCoreType *core, const Armv8aDecodedInsn32 *decoded);
Std_ReturnType aarch32_svc(TargetCoreType *core, uint32 imm);
Std_ReturnType aarch32_coprocessor(TargetCoreType *core, uint32 insn);
Std_ReturnType aarch32_wait(TargetCoreType *core, bool wfe);

#endif
