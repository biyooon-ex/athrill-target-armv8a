#ifndef ATHRILL_ARMV8A_PSCI_H
#define ATHRILL_ARMV8A_PSCI_H

#include "target_cpu.h"
#include "athrill_state.h"

void armv8a_psci_attach(void);
Std_ReturnType armv8a_psci_call(TargetCoreType *core);
void armv8a_psci_state(const AthrillStateParts *parts);

#endif
