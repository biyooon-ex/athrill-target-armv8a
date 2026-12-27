#ifndef ATHRILL_ARMV8A_AARCH32_EXEC_H
#define ATHRILL_ARMV8A_AARCH32_EXEC_H

#include "target_cpu.h"

Std_ReturnType aarch32_fetch(TargetCoreType *core, uint32 *insn);
Std_ReturnType aarch32_execute(TargetCoreType *core, uint32 insn);
Std_ReturnType aarch32_svc(TargetCoreType *core, uint32 imm);

#endif
