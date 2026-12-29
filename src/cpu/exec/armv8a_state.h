/*
 * The cores in a snapshot (docs/snapshot.md of the Athrill core).
 */
#ifndef ATHRILL_ARMV8A_STATE_H
#define ATHRILL_ARMV8A_STATE_H

#include "athrill_state.h"
#include "mpu.h"
#include "target_cpu.h"

/* The values of one core. Saving and loading empty its TLB. */
void armv8a_core_state(TargetCoreType *core, const MpuAddressMapType *map, const AthrillStateIo *io);

/* All values and the memory are there: what follows from them. The interrupt lines come before. */
void armv8a_core_loaded(TargetCoreType *core, const MpuAddressMapType *map, const AthrillStateParts *parts);

#endif
