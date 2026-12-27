#ifndef ATHRILL_ARMV8A_AARCH32_EXEC_H
#define ATHRILL_ARMV8A_AARCH32_EXEC_H

#include "target_cpu.h"

/* The instruction at an offset of a page; NONE: a T32 instruction goes over the page's end. */
Armv8aInsnKind aarch32_read_insn(const uint8 *page, uint32 offset, uint32 thumb, uint32 *insn);
void aarch32_decode(uint32 insn, Armv8aInsnKind kind, Armv8aDecodedInsn32 *decoded);

/* The decoded instruction at the pc: *found is one of the decode cache, or single. next_pc is set. */
Std_ReturnType aarch32_fetch(TargetCoreType *core, Armv8aDecodedInsn32 *single, const Armv8aDecodedInsn32 **found);
Std_ReturnType aarch32_execute(TargetCoreType *core, const Armv8aDecodedInsn32 *decoded);
Std_ReturnType aarch32_svc(TargetCoreType *core, uint32 imm);
Std_ReturnType aarch32_coprocessor(TargetCoreType *core, uint32 insn);
Std_ReturnType aarch32_wait(TargetCoreType *core, bool wfe);

#endif
