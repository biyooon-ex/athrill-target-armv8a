#include <stdint.h>

#define UART(offset) (*(volatile uint32_t *)(0x09000000UL + (offset)))

int main(void)
{
	UART(0x2CU) = 0x70U;
	UART(0x30U) = 0x301U;
	UART(0x00U) = '>';
	for (;;) {
		if ((UART(0x18U) & 0x10U) == 0U) {
			UART(0x00U) = UART(0x00U) & 0xFFU;
		}
	}
}
