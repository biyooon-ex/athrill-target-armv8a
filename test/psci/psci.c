/* Four cores, with only the primary running at entry. Only it writes to the UART. */
#include <stdint.h>

#define CORES 4U
#define UART_DR (*(volatile uint32_t *)0x09000000UL)
#define UART_FR (*(volatile uint32_t *)0x09000018UL)
#define UART_CR (*(volatile uint32_t *)0x09000030UL)
#define UART_FR_BUSY 0x08U
#define UART_FR_TXFF 0x20U
#define UART_ON 0x301U		/* with both directions */
#define GICD_CTLR (*(volatile uint32_t *)0x08000000UL)
#define GICD_SGIR (*(volatile uint32_t *)0x08000F00UL)
#define GICC_CTLR (*(volatile uint32_t *)0x08010000UL)
#define GICC_PMR (*(volatile uint32_t *)0x08010004UL)
#define GICC_IAR (*(volatile uint32_t *)0x0801000CUL)
#define GICC_EOIR (*(volatile uint32_t *)0x08010010UL)
#define PSCI_VERSION 0x84000000U
#define CPU_SUSPEND 0x84000001U
#define CPU_OFF 0x84000002U
#define CPU_ON 0xC4000003U
#define AFFINITY_INFO 0xC4000004U
#define MIGRATE_INFO_TYPE 0x84000006U
#define SYSTEM_OFF 0x84000008U
#define PSCI_FEATURES 0x8400000AU
#define ACQUIRE(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define RELEASE(p, value) __atomic_store_n(p, value, __ATOMIC_RELEASE)

extern void secondary(void);
extern void restarted(void);
extern void enter_el1(void);
extern char vectors[];

static struct {
	uint64_t context;
	uint64_t el;
	uint64_t daif;
	uint64_t mmu;
	uint32_t ready;
} reports[CORES];

static uint32_t stop;
uint32_t received;

static int64_t smc(uint32_t number, uint64_t a, uint64_t b, uint64_t c)
{
	register uint64_t x0 __asm__("x0") = number;
	register uint64_t x1 __asm__("x1") = a;
	register uint64_t x2 __asm__("x2") = b;
	register uint64_t x3 __asm__("x3") = c;

	__asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) : : "memory");
	return (int64_t)x0;
}

static void print(const char *text)
{
	while (*text != '\0') {
		while ((UART_FR & UART_FR_TXFF) != 0U) {
		}
		UART_DR = (uint8_t)*text;
		text++;
	}
}

static void number(int64_t value)
{
	char digits[21];
	uint32_t i = 20U;
	uint64_t magnitude = (uint64_t)value;

	print(" ");
	if (value < 0) {
		print("-");
		magnitude = 0U - magnitude;
	}
	digits[i] = '\0';
	do {
		i--;
		digits[i] = (char)('0' + (magnitude % 10U));
		magnitude /= 10U;
	} while (magnitude != 0U);
	print(&digits[i]);
}

static void result(const char *name, int64_t value)
{
	print(name);
	number(value);
	print("\n");
}

static int64_t affinity(uint32_t id)
{
	return smc(AFFINITY_INFO, id, 0U, 0U);
}

static void states(void)
{
	uint32_t id;

	print("affinity");
	for (id = 0U; id < CORES; id++) {
		number(affinity(id));
	}
	print("\n");
}

static void enable_gic(void)
{
	GICC_PMR = 0xFFU;
	GICC_CTLR = 1U;
	__asm__ volatile("dsb sy");
}

void secondary_main(uint64_t context, uint64_t el, uint64_t daif, uint64_t mmu, uint32_t id, uint32_t again)
{
	reports[id].context = context;
	reports[id].el = el;
	reports[id].daif = daif;
	reports[id].mmu = mmu;
	enable_gic();
	if (again) {
		/* The pending SGI must wait until the vector and routing are ready. */
		__asm__ volatile("msr vbar_el2, %0\n\tmsr hcr_el2, %1\n\tisb"
			: : "r"(vectors), "r"(0x80000010UL) : "memory");
		RELEASE(&reports[id].ready, 2U);
		while (ACQUIRE(&stop) != 2U) {
		}
		__asm__ volatile("msr daifclr, #2\n\tisb" : : : "memory");
	}
	else {
		RELEASE(&reports[id].ready, 1U);
		if (id == 1U) {
			while (ACQUIRE(&stop) == 0U) {
			}
			(void)smc(CPU_OFF, 0U, 0U, 0U);
			RELEASE(&received, 99U);
		}
	}
	for (;;) {
		__asm__ volatile("wfi");
	}
}

static void start(uint32_t id, void (*entry)(void), uint64_t context, uint32_t ready)
{
	result("CPU_ON", smc(CPU_ON, id, (uintptr_t)entry, context));
	while (ACQUIRE(&reports[id].ready) != ready) {
	}
	print("affinity X0 CurrentEL DAIF SCTLR_EL2.M");
	number(id);
	number(reports[id].context);
	number(reports[id].el);
	number(reports[id].daif);
	number(reports[id].mmu);
	print("\n");
}

static void restart(void)
{
	RELEASE(&stop, 1U);
	while (affinity(1U) != 1) {
	}
	states();
	GICD_SGIR = (1U << 17U) | 7U;
	__asm__ volatile("dsb sy");
	result("SGI while off", ACQUIRE(&received));
	start(1U, restarted, 1234U, 2U);
	result("SGI masked", ACQUIRE(&received));
	RELEASE(&stop, 2U);
	while (ACQUIRE(&received) == 0U) {
	}
	result("SGI enabled", ACQUIRE(&received));
}

void finish(void)
{
	uint32_t irq;

	result("EL1 PSCI_VERSION", smc(PSCI_VERSION, 0U, 0U, 0U));
	GICD_SGIR = (2U << 24U) | 9U;
	__asm__ volatile("dsb sy");
	result("standby", smc(CPU_SUSPEND, 0U, 0U, 0U));
	irq = GICC_IAR;
	GICC_EOIR = irq;
	result("pending SGI", irq);
	result("unknown function", smc(0x8400FFFFU, 0U, 0U, 0U));
	print("end\n");
	while ((UART_FR & UART_FR_BUSY) != 0U) {	/* the power goes off */
	}
	(void)smc(SYSTEM_OFF, 0U, 0U, 0U);
	for (;;) {
		__asm__ volatile("wfi");
	}
}

void primary(void)
{
	uint32_t id;

	UART_CR = UART_ON;
	GICD_CTLR = 1U;
	enable_gic();
	result("PSCI_VERSION", smc(PSCI_VERSION, 0U, 0U, 0U));
	result("features CPU_ON", smc(PSCI_FEATURES, CPU_ON, 0U, 0U));
	result("features unknown", smc(PSCI_FEATURES, 0x8400FFFFU, 0U, 0U));
	result("MIGRATE_INFO_TYPE", smc(MIGRATE_INFO_TYPE, 0U, 0U, 0U));
	states();
	for (id = 1U; id < CORES; id++) {
		start(id, secondary, 100U + id, 1U);
	}
	states();
	result("already on", smc(CPU_ON, 2U, (uintptr_t)secondary, 0U));
	result("unknown core", smc(CPU_ON, 4U, (uintptr_t)secondary, 0U));
	restart();
	states();
	__asm__ volatile("msr hcr_el2, %0\n\tisb" : : "r"(0x80000000UL) : "memory");
	enter_el1();
}
