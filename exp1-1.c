#include <stdint.h>
#include <stdbool.h>
#include "hw_memmap.h"
#include "debug.h"
#include "gpio.h"
#include "hw_types.h"
#include "hw_nvic.h"
#include "pin_map.h"
#include "sysctl.h"
#include "hw_gpio.h"
#include "hw_ints.h"
#include "timer.h"
#include "interrupt.h"

#define SYSTEM_CLOCK_HZ       16000000UL
#define BEATS_PER_REVOLUTION  4096UL         // 28BYJ-48: 64 steps/rev rotor, 1:64 gearbox
#define TARGET_RPM            1UL

// Timer load value = (clock * 60s) / (beats per rev * rpm) - 1
// Timer period = load + 1 = 234375 ticks ≈ 14.65 ms/step
#define TIMER_LOAD            ((SYSTEM_CLOCK_HZ * 60UL) / (BEATS_PER_REVOLUTION * TARGET_RPM) - 1)

// 4-phase 8-beat sequence: PF0=bit0, PF1=bit1, PF2=bit2, PF3=bit3
// Beat  1  2  3  4  5  6  7  8
// PF0   H  H  L  L  L  L  L  H
// PF1   L  H  H  H  L  L  L  L
// PF2   L  L  L  H  H  H  H  L
// PF3   L  L  L  L  L  H  H  H
static const uint8_t stepper_sequence[8] = {
    0x01,  // Beat 1: PF0
    0x03,  // Beat 2: PF0+PF1
    0x02,  // Beat 3: PF1
    0x06,  // Beat 4: PF1+PF2
    0x04,  // Beat 5: PF2
    0x0C,  // Beat 6: PF2+PF3
    0x08,  // Beat 7: PF3
    0x09,  // Beat 8: PF3+PF0
};

#define STEPPER_PINS  (GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3)

static uint8_t step_index = 0;

void S800_GPIO_Init(void);

int main(void)
{
    S800_GPIO_Init();

    SysCtlPeripheralEnable(SYSCTL_PERIPH_TIMER0);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_TIMER0))
    {
    }

    TimerConfigure(TIMER0_BASE, TIMER_CFG_PERIODIC);
    TimerLoadSet(TIMER0_BASE, TIMER_A, TIMER_LOAD);
    TimerIntEnable(TIMER0_BASE, TIMER_TIMA_TIMEOUT);
    IntEnable(INT_TIMER0A);
    IntMasterEnable();
    TimerEnable(TIMER0_BASE, TIMER_A);

    while (1)
    {
    }
}

void TIMER0A_Handler(void)
{
    TimerIntClear(TIMER0_BASE, TIMER_TIMA_TIMEOUT);

    GPIOPinWrite(GPIO_PORTF_BASE, STEPPER_PINS, stepper_sequence[sizeof(stepper_sequence) - 1 - step_index]);

    step_index++;
    if (step_index >= 8)
        step_index = 0;
}

void S800_GPIO_Init(void)
{
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOF);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOF))
    {
    }

    // Unlock PF0 (NMI pin requires unlock sequence)
    HWREG(GPIO_PORTF_BASE + GPIO_O_LOCK) = GPIO_LOCK_KEY;
    HWREG(GPIO_PORTF_BASE + GPIO_O_CR) |= GPIO_PIN_0;

    // Configure PF0-PF3 as outputs for stepper motor phases
    GPIOPinTypeGPIOOutput(GPIO_PORTF_BASE, STEPPER_PINS);
}
