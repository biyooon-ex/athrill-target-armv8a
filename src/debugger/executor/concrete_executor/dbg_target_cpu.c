#include "concrete_executor/target/dbg_target_cpu.h"
#include "cpu.h"
#include "arm_common/arm_profile.h"
#include <stdio.h>

void dbg_target_print_cpu(uint32 id)
{
	const TargetCoreType *core = &virtual_cpu.cores[id].core;
	uint32 i;

	if (core->reg.pstate.mode != 0U) {
		printf("***CPU<%u> AArch32 %s***\n", id, core->reg.pstate.thumb ? "Thumb" : "ARM");
		printf("PC  0x%08x CPSR 0x%08x\n", (uint32)core->reg.pc, (uint32)a64_spsr_from_pstate(core));
		for (i = 0U; i < 15U; i++) {
			printf("r%-2u 0x%08x%c", i, ArmR(core, i), ((i % 4U) == 3U) ? '\n' : ' ');
		}
		printf("\n");
		return;
	}
	printf("***CPU<%u> AArch64***\n", id);
	printf("PC  0x%016llx SP  0x%016llx N=%u Z=%u C=%u V=%u\n", core->reg.pc, core->reg.sp, core->reg.flags.n,
		core->reg.flags.z, core->reg.flags.c, core->reg.flags.v);
	printf("EL%u SPSel=%u DAIF=0x%x ESR_EL1 0x%08llx ELR_EL1 0x%016llx FAR_EL1 0x%016llx\n", core->reg.pstate.el,
		core->reg.pstate.sp, core->reg.pstate.daif, core->reg.system[A64_SYSREG_ESR_EL1],
		core->reg.system[A64_SYSREG_ELR_EL1], core->reg.system[A64_SYSREG_FAR_EL1]);
	for (i = 0U; i < 31U; i++) {
		printf("x%-2u 0x%016llx%c", i, core->reg.x[i], ((i % 4U) == 3U) ? '\n' : ' ');
	}
	printf("\n");
}

void cpu_debug_print_mpu_status(uint32 id)
{
	(void)id;
}
