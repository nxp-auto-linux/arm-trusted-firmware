/*
 * Copyright 2025-2026 NXP
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdbool.h>
#include <bl31/bl31.h>		/* for bl31_warm_entrypoint() */
#include <drivers/arm/gicv3.h>
#include <plat/common/platform.h>
#include "platform_def.h"
#include "s32cc_bl_common.h"
#include "s32cc_ncore.h"
#include "s32cc_psci.h"

/*
 * A secondary core that is not running Linux waits in one of two places,
 * and each one needs a different wake-up:
 *  - before its first PSCI CPU_ON, in s32r47_bl31_spin_loop(): WFE, polling
 *    for CPU_ON;
 *  - after a PSCI CPU_OFF, in sleep_wfi_loop(): WFI, waiting for CPU_ON and
 *    S32_SECONDARY_WAKE_SGI.
 *
 * Record which cores have already left the BL31 spin table. The primary core
 * never enters it.
 */
static bool s32r47_core_released[PLATFORM_CORE_COUNT] = {
	[S32_PLAT_PRIMARY_CPU] = true,
};

int s32_pwr_domain_on(u_register_t mpidr)
{
	int pos = plat_core_pos_by_mpidr(mpidr);
	uint32_t core_id;
	bool released;

	if (pos < 0)
		return PSCI_E_INTERN_FAIL;

	core_id = (unsigned int)pos;
	released = s32r47_core_released[core_id];

	/* The core waits in sleep_wfi_loop() and needs the wake-up SGI */
	if (released)
		update_core_state(core_id, CPU_USE_WFI_FOR_SLEEP,
				  CPU_USE_WFI_FOR_SLEEP);

	/* Do some chores on behalf of the secondary core. ICC setup must be
	 * done by the secondaries, because the interface is not memory-mapped.
	 */
	gicv3_rdistif_init(core_id);

	/* Kick the secondary core out of wfi */
	NOTICE("S32 TF-A: %s: booting up core %d (%u)\n", __func__, pos,
	       get_core_state(core_id, CPU_USE_WFI_FOR_SLEEP));

	if (s32cc_has_ncore() && is_core_in_secondary_cluster(core_id) &&
	    !ncore_is_caiu_online(A53_CLUSTER1_CAIU))
		ncore_caiu_online(A53_CLUSTER1_CAIU);

	if (s32cc_has_ncore() && !is_core_in_secondary_cluster(core_id) &&
	    !ncore_is_caiu_online(A53_CLUSTER0_CAIU))
		ncore_caiu_online(A53_CLUSTER0_CAIU);

	if (!released) {
		/* First boot: release the core from s32r47_bl31_spin_loop() */
		update_core_state(core_id, CPUIF_EN | CPU_ON, CPU_ON);
		s32r47_core_released[core_id] = true;

		dsbsy();
		sev();

		return PSCI_E_SUCCESS;
	}

	/*
	 * CPU_ON after CPU_OFF. Do not clear CPUIF_EN: sleep_wfi_loop() sets
	 * it once the wake-up SGI is enabled, and this core may get here
	 * before the target core has reached that point.
	 */
	update_core_state(core_id, CPU_ON, CPU_ON);

	while (get_core_state(core_id, CPUIF_EN | CPU_ON) != (CPUIF_EN | CPU_ON))
		;

	plat_ic_raise_el3_sgi(S32_SECONDARY_WAKE_SGI, mpidr);

	return PSCI_E_SUCCESS;
}
