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
#define BEATS_PER_REVOLUTION  4096UL
#define TARGET_RPM            1UL

// Timer load value = (clock * 60s) / (beats per rev * rpm) - 1
// Timer period = load + 1 = 234375 ticks ≈ 14.65 ms/step
#define TIMER_LOAD            ((SYSTEM_CLOCK_HZ * 60UL) / (BEATS_PER_REVOLUTION * TARGET_RPM) - 1)

// PF0=bit0, PF1=bit1, PF2=bit2, PF3=bit3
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

#define BUTTON_PJ0              GPIO_PIN_0
#define BUTTON_PJ1              GPIO_PIN_1
#define BUTTON_PINS_J           (GPIO_PIN_0 | GPIO_PIN_1)

volatile uint16_t motor_position          = 0;
volatile uint16_t home_position           = 0;
volatile uint8_t motor_direction          = 0;
volatile uint8_t home_reverse_enabled     = 0;
volatile uint8_t home_reverse_armed       = 0;
volatile uint8_t btn1_press_flag          = 0;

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
        if (btn1_press_flag)
        {
            btn1_press_flag = 0;
            motor_direction = !motor_direction;
        }
    }
}

void TIMER0A_Handler(void)
{
    static uint8_t btn1_prev      = 0;
    static uint8_t btn1_confirmed = 0;
    static uint8_t btn2_prev      = 0;
    static uint8_t btn2_confirmed = 0;

    TimerIntClear(TIMER0_BASE, TIMER_TIMA_TIMEOUT);

    uint8_t raw = GPIOPinRead(GPIO_PORTJ_BASE, BUTTON_PINS_J);

    uint8_t btn1_curr = (raw & BUTTON_PJ0) ? 0 : 1;
    if (btn1_curr && btn1_prev && !btn1_confirmed)
    {
        btn1_press_flag = 1;
        btn1_confirmed = 1;
    }
    if (!btn1_curr)
        btn1_confirmed = 0;
    btn1_prev = btn1_curr;

    uint8_t btn2_curr = (raw & BUTTON_PJ1) ? 0 : 1;
    if (btn2_curr && btn2_prev && !btn2_confirmed)
    {
        home_position = motor_position;
        home_reverse_enabled = 1;
        home_reverse_armed = 0;
        btn2_confirmed = 1;
    }
    if (!btn2_curr)
        btn2_confirmed = 0;
    btn2_prev = btn2_curr;

    if (home_reverse_enabled)
    {
        if (motor_position != home_position)
        {
            home_reverse_armed = 1;
        }
        else if (home_reverse_armed)
        {
            motor_direction = !motor_direction;
            home_reverse_armed = 0;
        }
    }

    uint8_t output = stepper_sequence[motor_position & 0x07];
    GPIOPinWrite(GPIO_PORTF_BASE, STEPPER_PINS, output);

    if (motor_direction == 0)
    {
        motor_position++;
        if (motor_position >= BEATS_PER_REVOLUTION)
            motor_position = 0;
    }
    else
    {
        if (motor_position == 0)
            motor_position = BEATS_PER_REVOLUTION - 1;
        else
            motor_position--;
    }
}

void S800_GPIO_Init(void)
{
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOJ);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOJ))
    {
    }
    GPIOPinTypeGPIOInput(GPIO_PORTJ_BASE, BUTTON_PINS_J);
    GPIOPadConfigSet(GPIO_PORTJ_BASE, BUTTON_PINS_J,
                     GPIO_STRENGTH_2MA, GPIO_PIN_TYPE_STD_WPU);

    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOF);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOF))
    {
    }

    HWREG(GPIO_PORTF_BASE + GPIO_O_LOCK) = GPIO_LOCK_KEY;
    HWREG(GPIO_PORTF_BASE + GPIO_O_CR) |= GPIO_PIN_0;

    GPIOPinTypeGPIOOutput(GPIO_PORTF_BASE, STEPPER_PINS);
}
