#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "inc/hw_memmap.h"
#include "inc/hw_types.h"
#include "inc/hw_ints.h"
#include "inc/hw_i2c.h"
#include "driverlib/debug.h"
#include "driverlib/gpio.h"
#include "driverlib/pin_map.h"
#include "driverlib/sysctl.h"
#include "driverlib/systick.h"
#include "driverlib/interrupt.h"
#include "driverlib/uart.h"
#include "driverlib/i2c.h"
#include "driverlib/pwm.h"
#include "driverlib/hibernate.h"

/* ============================================================================
 * System Clock & Timing Constants
 * ============================================================================ */
uint32_t ui32SysClock;

#define SYSTICK_FREQUENCY 1000UL

#define V_T2ms   2
#define V_T300ms 300
#define V_T500ms 500
#define V_T900ms 900
#define V_T1s    1000

#define BLINK_ON_TIME_MS  500
#define BLINK_OFF_TIME_MS 500
#define MODE_TIMEOUT_MS   5000

/* ============================================================================
 * I2C Addresses & Register Map
 * ============================================================================ */
#define TCA6424_I2CADDR 0x22
#define PCA9557_I2CADDR 0x18

#define PCA9557_INPUT     0x00
#define PCA9557_OUTPUT    0x01
#define PCA9557_POLINVERT 0x02
#define PCA9557_CONFIG    0x03

#define TCA6424_INPUT_PORT0  0x00
#define TCA6424_INPUT_PORT1  0x01
#define TCA6424_INPUT_PORT2  0x02
#define TCA6424_OUTPUT_PORT0 0x04
#define TCA6424_OUTPUT_PORT1 0x05
#define TCA6424_OUTPUT_PORT2 0x06
#define TCA6424_CONFIG_PORT0 0x0C
#define TCA6424_CONFIG_PORT1 0x0D
#define TCA6424_CONFIG_PORT2 0x0E

/* ============================================================================
 * Button Constants
 * ============================================================================ */
#define DEBOUNCE_TIME_MS     10
#define LONG_PRESS_TIME_MS   3000
#define REPEAT_PRESS_TIME_MS 200

/* ============================================================================
 * UART Constants
 * ============================================================================ */
#define MAX_COMMAND_TOKENS 10
#define MAX_TOKEN_LENGTH   15
#define UART_RX_BUF_SIZE   100

/* ============================================================================
 * 7-Segment Font (common-cathode, active-high, bit7=dp)
 * ============================================================================ */
static const uint8_t seg7[18] = {
    0x3F, /* 0 */ 0x06, /* 1 */ 0x5B, /* 2 */ 0x4F, /* 3 */
    0x66, /* 4 */ 0x6D, /* 5 */ 0x7D, /* 6 */ 0x07, /* 7 */
    0x7F, /* 8 */ 0x6F, /* 9 */ 0x77, /* A */ 0x7C, /* b */
    0x58, /* c */ 0x5E, /* d */ 0x79, /* E */ 0x71, /* F */
    0x00, /* blank */ 0x40, /* dash */
};

/* ============================================================================
 * Student Info — REPLACE WITH YOUR ACTUAL DATA
 * ============================================================================ */
/* Student ID: 524031910772 → last 8 digits: 31910772 */
static const uint8_t stuID_seg[8] = {
    0x4F, /* 3 */ 0x06, /* 1 */ 0x6F, /* 9 */ 0x06, /* 1 */
    0x3F, /* 0 */ 0x07, /* 7 */ 0x07, /* 7 */ 0x5B, /* 2 */
};

/* Name pinyin — REPLACE with your 7-seg name patterns (8 chars max) */
static const uint8_t name_seg[8] = {
    0x3E, /* U → fill in your name */ 0x76, /* H */
    0x77, /* A */ 0x3F, /* O */
    0x50, /* r */ 0x77, /* A */
    0x54, /* n */ 0x00, /* (unused) */
};

/* ============================================================================
 * Time & Date State
 * ============================================================================ */
int8_t   hh = 0, mm = 0, ss = 0;
int8_t   alm_hh = 25, alm_mm = 0, alm_ss = 0; /* 25 = alarm not set */
uint16_t year = 2026;
uint8_t  month = 5, day = 25;

/* Temp values for settings mode */
uint16_t temp_year;
uint8_t  temp_month, temp_day;
uint8_t  temp_hh, temp_mm, temp_ss;
uint8_t  temp_alm_hh, temp_alm_mm, temp_alm_ss;

/* Originals for rollback */
int8_t   orig_hh, orig_mm, orig_ss;
int16_t  orig_year;
uint8_t  orig_month, orig_day;
int8_t   orig_alm_hh, orig_alm_mm, orig_alm_ss;

bool unsaved_changes_active = false;
bool alarm_fired_this_period = false; /* prevents alarm re-trigger within same second */

/* ============================================================================
 * System Tick & Timing Flags
 * ============================================================================ */
volatile uint32_t g_system_tick = 0;

volatile bool clock2ms_flag   = false;
volatile bool clock300ms_flag = false;
volatile bool clock500ms_flag = false;
volatile bool clock900ms_flag = false;
volatile bool clock1s_flag    = false;

volatile uint32_t mode_timeout_timer = 0;
volatile bool mode_timeout_flag = false;

/* ============================================================================
 * Display State
 * ============================================================================ */
uint8_t master_display_buffer[18];
uint8_t cnt        = 0;
uint8_t rightshift = 0x01;
int8_t  shift_val  = 0;

bool shift_mode  = false; /* false=left, true=right */
bool shift_speed = false; /* false=slow(500ms), true=fast(300ms) */
bool shifting    = true;
bool disp_on     = true;

/* ============================================================================
 * System Mode & Settings
 * ============================================================================ */
typedef enum {
    MODE_FLOWING,
    MODE_DATE_SET,
    MODE_TIME_SET,
    MODE_ALARM_SET,
    MODE_ALARM_DISPLAY,
} system_mode_t;

typedef enum {
    FIELD_NONE,
    FIELD_YEAR,  FIELD_MONTH,  FIELD_DAY,
    FIELD_HOUR,  FIELD_MINUTE, FIELD_SECOND,
    FIELD_ALARM_HOUR, FIELD_ALARM_MINUTE, FIELD_ALARM_SECOND,
} setting_field_t;

system_mode_t  current_mode = MODE_FLOWING;
setting_field_t current_field = FIELD_NONE;
bool is_blinking = false;

/* ============================================================================
 * Boot Screen State
 * ============================================================================ */
typedef enum {
    BOOT_ALL_ON,
    BOOT_ALL_OFF,
    BOOT_ALL_ON2,
    BOOT_ID_SHOW,
    BOOT_ID_OFF,
    BOOT_ID_SHOW2,
    BOOT_NAME_SHOW,
    BOOT_NAME_OFF,
    BOOT_NAME_SHOW2,
    BOOT_DONE,
} boot_phase_t;

bool         init_flag  = true;
boot_phase_t boot_phase = BOOT_ALL_ON;

/* ============================================================================
 * Button State
 * ============================================================================ */
volatile uint8_t  raw_key_value      = 0xFF;
volatile uint32_t key_debounce_timer[8];
volatile uint32_t key_press_start_time[8];
volatile uint32_t key_long_press_timer[8];
volatile bool     key_states[8];
volatile bool     key_short_press_event[8];
volatile bool     key_long_press_event[8];
volatile bool     key_repeat_press_event[8];
volatile bool     button_activity = false; /* set by ISR, cleared by main loop */

/* ============================================================================
 * UART State
 * ============================================================================ */
uint8_t  uart_rx_buf[UART_RX_BUF_SIZE];
uint8_t  uart_rx_len = 0;
volatile uint8_t cmd_state = 0;
volatile bool    uart_fullwidth_detected = false;

typedef struct {
    uint8_t str[MAX_TOKEN_LENGTH + 1];
    uint8_t len;
} token_t;

token_t tokens[MAX_COMMAND_TOKENS];
uint8_t token_count = 0;

/* ============================================================================
 * I2C Primitives
 * ============================================================================ */
static void Delay(uint32_t n) {
    volatile uint32_t i;
    for (i = 0; i < n; i++) { }
}

uint8_t I2C0_WriteByte(uint8_t devAddr, uint8_t regAddr, uint8_t data) {
    while (I2CMasterBusy(I2C0_BASE)) { }
    I2CMasterSlaveAddrSet(I2C0_BASE, devAddr, false);
    I2CMasterDataPut(I2C0_BASE, regAddr);
    I2CMasterControl(I2C0_BASE, I2C_MASTER_CMD_BURST_SEND_START);
    while (I2CMasterBusy(I2C0_BASE)) { }
    if (I2CMasterErr(I2C0_BASE) != I2C_MASTER_ERR_NONE) return 1;

    I2CMasterDataPut(I2C0_BASE, data);
    I2CMasterControl(I2C0_BASE, I2C_MASTER_CMD_BURST_SEND_FINISH);
    while (I2CMasterBusy(I2C0_BASE)) { }
    return (uint8_t)I2CMasterErr(I2C0_BASE);
}

uint8_t I2C0_ReadByte(uint8_t devAddr, uint8_t regAddr) {
    uint8_t val;
    while (I2CMasterBusy(I2C0_BASE)) { }
    I2CMasterSlaveAddrSet(I2C0_BASE, devAddr, false);
    I2CMasterDataPut(I2C0_BASE, regAddr);
    I2CMasterControl(I2C0_BASE, I2C_MASTER_CMD_SINGLE_SEND);
    while (I2CMasterBusBusy(I2C0_BASE)) { }
    if (I2CMasterErr(I2C0_BASE) != I2C_MASTER_ERR_NONE) return 0xFF;
    Delay(5);

    I2CMasterSlaveAddrSet(I2C0_BASE, devAddr, true);
    I2CMasterControl(I2C0_BASE, I2C_MASTER_CMD_SINGLE_RECEIVE);
    while (I2CMasterBusBusy(I2C0_BASE)) { }
    if (I2CMasterErr(I2C0_BASE) != I2C_MASTER_ERR_NONE) return 0xFF;
    val = I2CMasterDataGet(I2C0_BASE);
    Delay(5);
    return val;
}

/* ============================================================================
 * Hardware Initialization
 * ============================================================================ */
void I2C0_Init(void) {
    SysCtlPeripheralEnable(SYSCTL_PERIPH_I2C0);
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOB);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_I2C0)) { }
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOB)) { }

    GPIOPinConfigure(GPIO_PB2_I2C0SCL);
    GPIOPinConfigure(GPIO_PB3_I2C0SDA);
    GPIOPinTypeI2CSCL(GPIO_PORTB_BASE, GPIO_PIN_2);
    GPIOPinTypeI2C(GPIO_PORTB_BASE, GPIO_PIN_3);

    I2CMasterInitExpClk(I2C0_BASE, ui32SysClock, true);
    I2CMasterEnable(I2C0_BASE);

    /* TCA6424: Port0=buttons(input), Port1=segments(output), Port2=digit sel(output) */
    I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_CONFIG_PORT0, 0xFF);
    I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_CONFIG_PORT1, 0x00);
    I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_CONFIG_PORT2, 0x00);

    /* PCA9557: all output, initially high (LEDs off) */
    I2C0_WriteByte(PCA9557_I2CADDR, PCA9557_CONFIG, 0x00);
    I2C0_WriteByte(PCA9557_I2CADDR, PCA9557_OUTPUT, 0xFF);
}

void Hibernate_Init(void) {
    SysCtlPeripheralEnable(SYSCTL_PERIPH_HIBERNATE);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_HIBERNATE)) { }
    HibernateEnableExpClk(ui32SysClock);
    HibernateClockConfig(HIBERNATE_OSC_LOWDRIVE);
    HibernateRTCEnable();
}

void SysTick_Init(void) {
    SysTickPeriodSet(ui32SysClock / SYSTICK_FREQUENCY);
    SysTickIntEnable();
    SysTickEnable();
}

void UART0_Init(void) {
    SysCtlPeripheralEnable(SYSCTL_PERIPH_UART0);
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOA);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOA)) { }

    GPIOPinConfigure(GPIO_PA0_U0RX);
    GPIOPinConfigure(GPIO_PA1_U0TX);
    GPIOPinTypeUART(GPIO_PORTA_BASE, GPIO_PIN_0 | GPIO_PIN_1);

    UARTConfigSetExpClk(UART0_BASE, ui32SysClock, 115200,
                        UART_CONFIG_WLEN_8 | UART_CONFIG_STOP_ONE | UART_CONFIG_PAR_NONE);
    UARTFIFOLevelSet(UART0_BASE, UART_FIFO_TX1_8, UART_FIFO_RX7_8);
    IntEnable(INT_UART0);
    UARTIntEnable(UART0_BASE, UART_INT_RX | UART_INT_RT);
}

void PWM_Init(void) {
    SysCtlPeripheralEnable(SYSCTL_PERIPH_PWM0);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_PWM0)) { }
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOK);
    while (!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOK)) { }

    GPIOPinConfigure(GPIO_PK5_M0PWM7);
    GPIOPinTypePWM(GPIO_PORTK_BASE, GPIO_PIN_5);
    PWMOutputState(PWM0_BASE, PWM_OUT_7_BIT, true);
    PWMGenConfigure(PWM0_BASE, PWM_GEN_3, PWM_GEN_MODE_DOWN | PWM_GEN_MODE_NO_SYNC);
}

void PWM_Start(uint32_t freqHz) {
    PWMGenDisable(PWM0_BASE, PWM_GEN_3);
    PWMGenPeriodSet(PWM0_BASE, PWM_GEN_3, ui32SysClock / freqHz);
    PWMPulseWidthSet(PWM0_BASE, PWM_OUT_7, PWMGenPeriodGet(PWM0_BASE, PWM_GEN_3) / 2);
    PWMGenEnable(PWM0_BASE, PWM_GEN_3);
}

void PWM_Stop(void) {
    PWMGenDisable(PWM0_BASE, PWM_GEN_3);
}

/* ============================================================================
 * UART TX (non-blocking)
 * ============================================================================ */
void UART_PutStrNB(uint32_t base, const uint8_t *msg) {
    while (*msg) {
        if (UARTCharPutNonBlocking(base, *msg))
            msg++;
    }
}

/* ============================================================================
 * Days-in-month helper
 * ============================================================================ */
static uint8_t DaysInMonth(uint8_t m, uint16_t y) {
    if (m == 4 || m == 6 || m == 9 || m == 11) return 30;
    if (m == 2) return ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0)) ? 29 : 28;
    return 31;
}

/* ============================================================================
 * Display Functions
 * ============================================================================ */
static void FillDisplayBuffer(void) {
    master_display_buffer[0]  = seg7[(year / 1000) % 10];
    master_display_buffer[1]  = seg7[(year / 100) % 10];
    master_display_buffer[2]  = seg7[(year / 10) % 10];
    master_display_buffer[3]  = seg7[year % 10] | 0x80;
    master_display_buffer[4]  = seg7[month / 10];
    master_display_buffer[5]  = seg7[month % 10] | 0x80;
    master_display_buffer[6]  = seg7[day / 10];
    master_display_buffer[7]  = seg7[day % 10];
    master_display_buffer[8]  = seg7[16];
    master_display_buffer[9]  = seg7[16];
    master_display_buffer[10] = seg7[hh / 10];
    master_display_buffer[11] = seg7[hh % 10] | 0x80;
    master_display_buffer[12] = seg7[mm / 10];
    master_display_buffer[13] = seg7[mm % 10] | 0x80;
    master_display_buffer[14] = seg7[ss / 10];
    master_display_buffer[15] = seg7[ss % 10];
    master_display_buffer[16] = seg7[16];
    master_display_buffer[17] = seg7[16];
}

static void Update7SegDisplay(void) {
    uint8_t seg_data = seg7[16];
    uint8_t led_out;

    if (!disp_on) {
        I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_OUTPUT_PORT2, 0x00);
        I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_OUTPUT_PORT1, 0x00);
        I2C0_WriteByte(PCA9557_I2CADDR, PCA9557_OUTPUT, 0xFF);
        cnt++;
        rightshift <<= 1;
        if (cnt >= 8) { cnt = 0; rightshift = 0x01; }
        return;
    }

    /* Boot screen overlay */
    if (init_flag) {
        switch (boot_phase) {
        case BOOT_ALL_ON:
        case BOOT_ALL_ON2:
            seg_data = 0xFF;
            led_out  = 0x00; /* all LEDs ON */
            break;
        case BOOT_ALL_OFF:
        case BOOT_ID_OFF:
        case BOOT_NAME_OFF:
            seg_data = 0x00;
            led_out  = 0xFF; /* all LEDs OFF */
            break;
        case BOOT_ID_SHOW:
        case BOOT_ID_SHOW2:
            seg_data = stuID_seg[cnt];
            led_out  = 0xFF;
            break;
        case BOOT_NAME_SHOW:
        case BOOT_NAME_SHOW2:
            seg_data = name_seg[cnt];
            led_out  = 0xFF;
            break;
        default:
            seg_data = 0x00;
            led_out  = 0xFF;
            break;
        }

        if (boot_phase == BOOT_ALL_ON || boot_phase == BOOT_ALL_OFF ||
            boot_phase == BOOT_ALL_ON2 || boot_phase == BOOT_ID_OFF ||
            boot_phase == BOOT_NAME_OFF) {
            I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_OUTPUT_PORT2, 0xFF);
        } else {
            I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_OUTPUT_PORT2, rightshift);
        }
        I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_OUTPUT_PORT1, seg_data);
        I2C0_WriteByte(PCA9557_I2CADDR, PCA9557_OUTPUT, led_out);

        cnt++;
        rightshift <<= 1;
        if (cnt >= 8) { cnt = 0; rightshift = 0x01; }
        return;
    }

    /* Normal display */
    I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_OUTPUT_PORT2, 0x00);

    if (current_mode == MODE_FLOWING) {
        uint8_t idx = (uint8_t)((shift_val + cnt) % 18);
        seg_data = master_display_buffer[idx];
    } else if (current_mode == MODE_DATE_SET) {
        if (cnt == 0)      seg_data = seg7[(temp_year / 1000) % 10];
        else if (cnt == 1) seg_data = seg7[(temp_year / 100) % 10];
        else if (cnt == 2) seg_data = seg7[(temp_year / 10) % 10];
        else if (cnt == 3) seg_data = seg7[temp_year % 10] | 0x80;
        else if (cnt == 4) seg_data = seg7[temp_month / 10];
        else if (cnt == 5) seg_data = seg7[temp_month % 10] | 0x80;
        else if (cnt == 6) seg_data = seg7[temp_day / 10];
        else if (cnt == 7) seg_data = seg7[temp_day % 10];
        else               seg_data = seg7[16];

        if (is_blinking && (g_system_tick % (BLINK_ON_TIME_MS + BLINK_OFF_TIME_MS)) >= BLINK_ON_TIME_MS) {
            bool off = false;
            if (current_field == FIELD_YEAR  && cnt <= 3) off = true;
            if (current_field == FIELD_MONTH && cnt >= 4 && cnt <= 5) off = true;
            if (current_field == FIELD_DAY   && cnt >= 6 && cnt <= 7) off = true;
            if (off) seg_data = seg7[16];
        }
    } else if (current_mode == MODE_TIME_SET) {
        if (cnt == 0 || cnt == 7) seg_data = seg7[16];
        else if (cnt == 1) seg_data = seg7[temp_hh / 10];
        else if (cnt == 2) seg_data = seg7[temp_hh % 10] | 0x80;
        else if (cnt == 3) seg_data = seg7[temp_mm / 10];
        else if (cnt == 4) seg_data = seg7[temp_mm % 10] | 0x80;
        else if (cnt == 5) seg_data = seg7[temp_ss / 10];
        else if (cnt == 6) seg_data = seg7[temp_ss % 10];
        else               seg_data = seg7[16];

        if (is_blinking && (g_system_tick % (BLINK_ON_TIME_MS + BLINK_OFF_TIME_MS)) >= BLINK_ON_TIME_MS) {
            bool off = false;
            if (current_field == FIELD_HOUR   && cnt >= 1 && cnt <= 2) off = true;
            if (current_field == FIELD_MINUTE && cnt >= 3 && cnt <= 4) off = true;
            if (current_field == FIELD_SECOND && cnt >= 5 && cnt <= 6) off = true;
            if (off) seg_data = seg7[16];
        }
    } else if (current_mode == MODE_ALARM_SET) {
        if (cnt == 0 || cnt == 7) seg_data = seg7[16];
        else if (cnt == 1) seg_data = seg7[temp_alm_hh / 10];
        else if (cnt == 2) seg_data = seg7[temp_alm_hh % 10] | 0x80;
        else if (cnt == 3) seg_data = seg7[temp_alm_mm / 10];
        else if (cnt == 4) seg_data = seg7[temp_alm_mm % 10] | 0x80;
        else if (cnt == 5) seg_data = seg7[temp_alm_ss / 10];
        else if (cnt == 6) seg_data = seg7[temp_alm_ss % 10];
        else               seg_data = seg7[16];

        if (is_blinking && (g_system_tick % (BLINK_ON_TIME_MS + BLINK_OFF_TIME_MS)) >= BLINK_ON_TIME_MS) {
            bool off = false;
            if (current_field == FIELD_ALARM_HOUR   && cnt >= 1 && cnt <= 2) off = true;
            if (current_field == FIELD_ALARM_MINUTE && cnt >= 3 && cnt <= 4) off = true;
            if (current_field == FIELD_ALARM_SECOND && cnt >= 5 && cnt <= 6) off = true;
            if (off) seg_data = seg7[16];
        }
    } else if (current_mode == MODE_ALARM_DISPLAY) {
        if (cnt == 0)      seg_data = seg7[10];
        else if (cnt == 1) seg_data = 0x38;
        else if (cnt == 2) seg_data = (alm_hh == 25) ? seg7[16] : seg7[alm_hh / 10];
        else if (cnt == 3) seg_data = (alm_hh == 25) ? seg7[16] : (seg7[alm_hh % 10] | 0x80);
        else if (cnt == 4) seg_data = (alm_hh == 25) ? seg7[16] : seg7[alm_mm / 10];
        else if (cnt == 5) seg_data = (alm_hh == 25) ? seg7[16] : (seg7[alm_mm % 10] | 0x80);
        else if (cnt == 6) seg_data = (alm_hh == 25) ? seg7[16] : seg7[alm_ss / 10];
        else if (cnt == 7) seg_data = (alm_hh == 25) ? seg7[16] : seg7[alm_ss % 10];
        else               seg_data = seg7[16];
    }

    I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_OUTPUT_PORT1, seg_data);
    I2C0_WriteByte(TCA6424_I2CADDR, TCA6424_OUTPUT_PORT2, rightshift);
    I2C0_WriteByte(PCA9557_I2CADDR, PCA9557_OUTPUT, ~rightshift);

    cnt++;
    rightshift <<= 1;
    if (cnt >= 8) { cnt = 0; rightshift = 0x01; }
}

static void UpdateDisplayShift(void) {
    if (shift_mode == false) {
        shift_val++;
        if (shift_val >= 18) shift_val = 0;
    } else {
        shift_val--;
        if (shift_val < 0) shift_val = 17;
    }
}

/* ============================================================================
 * Hibernate RTC Save/Restore
 * ============================================================================ */
static void Hibernate_SaveTime(void) {
    uint32_t data[4];
    uint32_t rtc = HibernateRTCGet();
    data[0] = ((uint32_t)(uint8_t)hh << 16) | ((uint32_t)(uint8_t)mm << 8) | (uint32_t)(uint8_t)ss;
    data[1] = rtc;
    data[2] = ((uint32_t)(uint8_t)alm_hh << 16) | ((uint32_t)(uint8_t)alm_mm << 8) | (uint32_t)(uint8_t)alm_ss;
    data[3] = (year << 16) | ((uint32_t)month << 8) | (uint32_t)day;
    HibernateDataSet(data, 4);
}

static bool Hibernate_RestoreTime(void) {
    uint32_t data[4];
    uint32_t cur_rtc, saved_rtc, elapsed;
    uint32_t total_sec, total_days;
    uint8_t s_hh, s_mm, s_ss, dim;
    uint16_t s_year;
    uint8_t s_month, s_day;
    uint8_t s_alm_hh, s_alm_mm, s_alm_ss;

    HibernateDataGet(data, 4);
    saved_rtc = data[1];
    cur_rtc = HibernateRTCGet();

    if (cur_rtc < saved_rtc) return false;

    elapsed = cur_rtc - saved_rtc;
    if (elapsed > 86400UL * 365) return false; /* > 1 year, probably garbage */

    /* Unpack and advance time */
    s_hh = (uint8_t)((data[0] >> 16) & 0xFF);
    s_mm = (uint8_t)((data[0] >> 8) & 0xFF);
    s_ss = (uint8_t)(data[0] & 0xFF);

    if (s_hh > 23 || s_mm > 59 || s_ss > 59) return false;

    total_sec  = (uint32_t)s_hh * 3600 + (uint32_t)s_mm * 60 + (uint32_t)s_ss + elapsed;
    total_days = total_sec / 86400;
    hh = (int8_t)((total_sec / 3600) % 24);
    mm = (int8_t)((total_sec / 60) % 60);
    ss = (int8_t)(total_sec % 60);

    /* Restore date and advance by elapsed days */
    s_year  = (uint16_t)((data[3] >> 16) & 0xFFFF);
    s_month = (uint8_t)((data[3] >> 8) & 0xFF);
    s_day   = (uint8_t)(data[3] & 0xFF);
    if (s_year >= 2000 && s_year <= 2099 && s_month >= 1 && s_month <= 12 && s_day >= 1 && s_day <= 31) {
        year = s_year; month = s_month; day = s_day;
        while (total_days > 0) {
            day++;
            dim = DaysInMonth(month, year);
            if (day > dim) { day = 1; month++;
                if (month > 12) { month = 1; year++; }
            }
            total_days--;
        }
    }

    /* Restore alarm */
    s_alm_hh = (uint8_t)((data[2] >> 16) & 0xFF);
    s_alm_mm = (uint8_t)((data[2] >> 8) & 0xFF);
    s_alm_ss = (uint8_t)(data[2] & 0xFF);
    if (s_alm_hh <= 23 || s_alm_hh == 25) {
        alm_hh = (int8_t)s_alm_hh; alm_mm = (int8_t)s_alm_mm; alm_ss = (int8_t)s_alm_ss;
    }

    return true;
}

/* ============================================================================
 * Boot Screen — advances boot_phase on clock500ms_flag
 * ============================================================================ */
static void AdvanceBootPhase(void) {
    boot_phase++;
    if (boot_phase >= BOOT_DONE) {
        /* Boot complete */
        if (!Hibernate_RestoreTime()) {
            hh = 0; mm = 0; ss = 0;
            year = 2026; month = 5; day = 25;
        }
        FillDisplayBuffer();
        cnt = 0;
        rightshift = 0x01;
        init_flag = false;

        orig_hh = hh; orig_mm = mm; orig_ss = ss;
        orig_year = year; orig_month = month; orig_day = day;
        orig_alm_hh = alm_hh; orig_alm_mm = alm_mm; orig_alm_ss = alm_ss;
    }
}

/* ============================================================================
 * Alarm Check
 * ============================================================================ */
static void CheckAlarm(void) {
    if (hh == alm_hh && mm == alm_mm && ss == alm_ss && alm_hh != 25) {
        if (!alarm_fired_this_period) {
            PWM_Start(500);
            alarm_fired_this_period = true;
        }
    } else {
        alarm_fired_this_period = false;
    }
}

/* ============================================================================
 * Button Event Processing (called from main loop)
 * ============================================================================ */
static void ProcessButtonEvents(void) {
    uint8_t i;
    for (i = 0; i < 8; i++) {
        if (key_short_press_event[i]) {
            key_short_press_event[i] = false;
            PWM_Stop();

            switch (i) {
            case 0: shift_mode = !shift_mode; break;
            case 1: shift_speed = !shift_speed; break;
            case 2: shifting = !shifting; break;
            case 3:
                if (current_mode != MODE_FLOWING) {
                    hh = orig_hh; mm = orig_mm; ss = orig_ss;
                    year = (uint16_t)orig_year; month = orig_month; day = orig_day;
                    alm_hh = orig_alm_hh; alm_mm = orig_alm_mm; alm_ss = orig_alm_ss;
                    unsaved_changes_active = false;
                    current_mode = MODE_FLOWING;
                    current_field = FIELD_NONE;
                    is_blinking = false;
                    FillDisplayBuffer();
                }
                break;
            case 4:
                if (current_mode == MODE_DATE_SET) {
                    year = temp_year; month = temp_month; day = temp_day;
                    FillDisplayBuffer();
                } else if (current_mode == MODE_TIME_SET) {
                    hh = (int8_t)temp_hh; mm = (int8_t)temp_mm; ss = (int8_t)temp_ss;
                    FillDisplayBuffer();
                } else if (current_mode == MODE_ALARM_SET) {
                    alm_hh = (int8_t)temp_alm_hh; alm_mm = (int8_t)temp_alm_mm; alm_ss = (int8_t)temp_alm_ss;
                } else if (current_mode == MODE_FLOWING) {
                    current_mode = MODE_ALARM_DISPLAY;
                }
                break;
            case 5:
                if (current_mode == MODE_DATE_SET) {
                    if (current_field == FIELD_YEAR)  { temp_year++; if (temp_year > 2099) temp_year = 2000; }
                    if (current_field == FIELD_MONTH) { temp_month++; if (temp_month > 12) temp_month = 1; }
                    if (current_field == FIELD_DAY)   { temp_day++; if (temp_day > 31) temp_day = 1; }
                } else if (current_mode == MODE_TIME_SET) {
                    if (current_field == FIELD_HOUR)   { temp_hh++; if (temp_hh > 23) temp_hh = 0; }
                    if (current_field == FIELD_MINUTE) { temp_mm++; if (temp_mm > 59) temp_mm = 0; }
                    if (current_field == FIELD_SECOND) { temp_ss++; if (temp_ss > 59) temp_ss = 0; }
                } else if (current_mode == MODE_ALARM_SET) {
                    if (current_field == FIELD_ALARM_HOUR)   { temp_alm_hh++; if (temp_alm_hh > 23) temp_alm_hh = 0; }
                    if (current_field == FIELD_ALARM_MINUTE) { temp_alm_mm++; if (temp_alm_mm > 59) temp_alm_mm = 0; }
                    if (current_field == FIELD_ALARM_SECOND) { temp_alm_ss++; if (temp_alm_ss > 59) temp_alm_ss = 0; }
                }
                break;
            case 6:
                if (current_mode == MODE_DATE_SET) {
                    if (current_field == FIELD_NONE || current_field == FIELD_DAY)
                        current_field = FIELD_YEAR;
                    else if (current_field == FIELD_YEAR)  current_field = FIELD_MONTH;
                    else if (current_field == FIELD_MONTH) current_field = FIELD_DAY;
                } else if (current_mode == MODE_TIME_SET) {
                    if (current_field == FIELD_NONE || current_field == FIELD_SECOND)
                        current_field = FIELD_HOUR;
                    else if (current_field == FIELD_HOUR)   current_field = FIELD_MINUTE;
                    else if (current_field == FIELD_MINUTE) current_field = FIELD_SECOND;
                } else if (current_mode == MODE_ALARM_SET) {
                    if (current_field == FIELD_NONE || current_field == FIELD_ALARM_SECOND)
                        current_field = FIELD_ALARM_HOUR;
                    else if (current_field == FIELD_ALARM_HOUR)   current_field = FIELD_ALARM_MINUTE;
                    else if (current_field == FIELD_ALARM_MINUTE) current_field = FIELD_ALARM_SECOND;
                }
                break;
            case 7:
                if (current_mode == MODE_FLOWING) {
                    temp_year = year; temp_month = month; temp_day = day;
                    current_mode = MODE_DATE_SET;
                    current_field = FIELD_YEAR;
                    is_blinking = true;
                } else if (current_mode == MODE_DATE_SET) {
                    current_mode = MODE_TIME_SET;
                    temp_hh = (uint8_t)hh; temp_mm = (uint8_t)mm; temp_ss = (uint8_t)ss;
                    current_field = FIELD_HOUR;
                } else if (current_mode == MODE_TIME_SET) {
                    current_mode = MODE_ALARM_SET;
                    temp_alm_hh = (uint8_t)alm_hh; temp_alm_mm = (uint8_t)alm_mm; temp_alm_ss = (uint8_t)alm_ss;
                    if (temp_alm_hh == 25) { temp_alm_hh = 0; temp_alm_mm = 0; temp_alm_ss = 0; }
                    current_field = FIELD_ALARM_HOUR;
                } else if (current_mode == MODE_ALARM_SET) {
                    current_mode = MODE_FLOWING;
                    current_field = FIELD_NONE;
                    is_blinking = false;
                    FillDisplayBuffer();
                }
                break;
            }
        }

        if (key_long_press_event[i]) {
            key_long_press_event[i] = false;
            if (i == 7) {
                orig_hh = hh; orig_mm = mm; orig_ss = ss;
                orig_year = year; orig_month = month; orig_day = day;
                orig_alm_hh = alm_hh; orig_alm_mm = alm_mm; orig_alm_ss = alm_ss;
                unsaved_changes_active = false;
                Hibernate_SaveTime();
                current_mode = MODE_FLOWING;
                current_field = FIELD_NONE;
                is_blinking = false;
                FillDisplayBuffer();
            }
        }
    }
}

/* ============================================================================
 * Mode Timeout Handler
 * ============================================================================ */
static void HandleModeTimeout(void) {
    mode_timeout_flag = false;
    if (current_mode == MODE_ALARM_DISPLAY) {
        current_mode = MODE_FLOWING;
        FillDisplayBuffer();
        return;
    }
    if (current_mode != MODE_FLOWING) {
        hh = orig_hh; mm = orig_mm; ss = orig_ss;
        year = (uint16_t)orig_year; month = orig_month; day = orig_day;
        alm_hh = orig_alm_hh; alm_mm = orig_alm_mm; alm_ss = orig_alm_ss;
        unsaved_changes_active = false;
        current_mode = MODE_FLOWING;
        current_field = FIELD_NONE;
        is_blinking = false;
        FillDisplayBuffer();
        UART_PutStrNB(UART0_BASE, (const uint8_t *)"Timeout. Reverted to clock display.\r\n");
    }
}

/* ============================================================================
 * UART Command Processing
 * ============================================================================ */
static uint8_t ToUpper(uint8_t c) {
    if (c >= 'a' && c <= 'z') return (uint8_t)(c - 'a' + 'A');
    return c;
}

static void ParseUartInput(void) {
    uint8_t i = 0, ti;
    token_count = 0;
    memset(tokens, 0, sizeof(tokens));

    while (uart_rx_buf[i] && token_count < MAX_COMMAND_TOKENS) {
        while (uart_rx_buf[i] == ' ') i++;
        if (!uart_rx_buf[i]) break;

        ti = 0;
        while (uart_rx_buf[i] && uart_rx_buf[i] != ' ' && ti < MAX_TOKEN_LENGTH) {
            tokens[token_count].str[ti++] = uart_rx_buf[i++];
        }
        tokens[token_count].str[ti] = '\0';
        tokens[token_count].len = ti;
        token_count++;
    }
}

static bool TokenMatch(uint8_t ti, const char *expected) {
    uint8_t i;
    if (ti >= token_count) return false;
    for (i = 0; expected[i]; i++) {
        if (i >= tokens[ti].len) return false;
        if (ToUpper(tokens[ti].str[i]) != (uint8_t)expected[i]) return false;
    }
    return (i == tokens[ti].len);
}

/* Checks if a single-token command looks like concatenated words (e.g. GETTIME) */
static bool LooksLikeConcatCmd(uint8_t ti) {
    const char *prefixes[] = {"GET", "SET", "INIT", NULL};
    uint8_t pi;
    for (pi = 0; prefixes[pi]; pi++) {
        uint8_t plen = 0;
        while (prefixes[pi][plen]) plen++;
        if (tokens[ti].len > plen) {
            uint8_t j;
            bool match = true;
            for (j = 0; j < plen; j++) {
                if (ToUpper(tokens[ti].str[j]) != (uint8_t)prefixes[pi][j]) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
    }
    return false;
}

static void ProcessUartCommand(void) {
    char buf[32]; /* single buffer for all sprintf responses */
    char timebuf[16], datebuf[16], albuf[16];
    int tlen, dlen, alen;
    unsigned int th, tm, ts, ty, td, ah, am, as;
    uint8_t ti, ci;

    if (!cmd_state) return;
    cmd_state = 0;

    /* Full-width character check */
    if (uart_fullwidth_detected) {
        uart_fullwidth_detected = false;
        UART_PutStrNB(UART0_BASE, (const uint8_t *)
            "ERROR: Full-width (full-angle) characters detected. Please use half-width ASCII only.\r\n");
        return;
    }

    ParseUartInput();
    if (token_count == 0) return;

    /* No-space concatenated command detection */
    if (token_count == 1 && LooksLikeConcatCmd(0) &&
        !TokenMatch(0, "?") && !TokenMatch(0, "HELP")) {
        UART_PutStrNB(UART0_BASE, (const uint8_t *)
            "ERROR: Commands require spaces between words. Example: 'GET TIME' not 'GETTIME'.\r\n"
            "Type ? for help.\r\n");
        return;
    }

    /* ? or HELP */
    if (TokenMatch(0, "?") || TokenMatch(0, "HELP")) {
        UART_PutStrNB(UART0_BASE, (const uint8_t *)
            "\r\n=== Digital Clock Commands ===\r\n"
            "INIT CLOCK              - Reset clock to default\r\n"
            "SET TIME HH:MM:SS       - Set current time\r\n"
            "SET DATE YY-MM-DD       - Set current date\r\n"
            "SET ALARM TIME HH:MM:SS - Set alarm time\r\n"
            "GET TIME                - Query current time\r\n"
            "GET DATE                - Query current date\r\n"
            "GET ALARM               - Query alarm setting\r\n"
            "? or HELP               - Show this help\r\n"
            "Commands are case-insensitive and space-tolerant.\r\n"
            "Use half-width ASCII only. All commands end with Enter.\r\n\r\n");
        return;
    }

    /* INIT CLOCK */
    if (TokenMatch(0, "INIT") && token_count >= 2 && TokenMatch(1, "CLOCK")) {
        hh = 0; mm = 0; ss = 0;
        year = 2026; month = 5; day = 25;
        alm_hh = 25; alm_mm = 0; alm_ss = 0;
        orig_hh = hh; orig_mm = mm; orig_ss = ss;
        orig_year = year; orig_month = month; orig_day = day;
        orig_alm_hh = alm_hh; orig_alm_mm = alm_mm; orig_alm_ss = alm_ss;
        FillDisplayBuffer();
        Hibernate_SaveTime();
        UART_PutStrNB(UART0_BASE, (const uint8_t *)"Clock initialized.\r\n");
        return;
    }

    /* GET TIME */
    if (TokenMatch(0, "GET") && token_count >= 2 && TokenMatch(1, "TIME")) {
        sprintf(buf, "TIME: %02d:%02d:%02d\r\n", hh, mm, ss);
        UART_PutStrNB(UART0_BASE, (const uint8_t *)buf);
        return;
    }

    /* GET DATE */
    if (TokenMatch(0, "GET") && token_count >= 2 && TokenMatch(1, "DATE")) {
        sprintf(buf, "DATE: %02d-%02d-%02d\r\n", year % 100, month, day);
        UART_PutStrNB(UART0_BASE, (const uint8_t *)buf);
        return;
    }

    /* GET ALARM */
    if (TokenMatch(0, "GET") && token_count >= 2 && TokenMatch(1, "ALARM")) {
        if (alm_hh == 25) {
            UART_PutStrNB(UART0_BASE, (const uint8_t *)"ALARM: not set\r\n");
        } else {
            sprintf(buf, "ALARM: %02d:%02d:%02d\r\n", alm_hh, alm_mm, alm_ss);
            UART_PutStrNB(UART0_BASE, (const uint8_t *)buf);
        }
        return;
    }

    /* SET TIME HH:MM:SS */
    if (TokenMatch(0, "SET") && token_count >= 4 && TokenMatch(1, "TIME")) {
        tlen = 0;
        for (ti = 2; ti < token_count && tlen < 15; ti++) {
            for (ci = 0; ci < tokens[ti].len && tlen < 15; ci++)
                timebuf[tlen++] = (char)tokens[ti].str[ci];
        }
        timebuf[tlen] = '\0';
        if (sscanf(timebuf, "%u:%u:%u", &th, &tm, &ts) == 3) {
            if (th <= 23 && tm <= 59 && ts <= 59) {
                hh = (int8_t)th; mm = (int8_t)tm; ss = (int8_t)ts;
                FillDisplayBuffer();
                Hibernate_SaveTime();
                orig_hh = hh; orig_mm = mm; orig_ss = ss;
                sprintf(buf, "Time set: %02d:%02d:%02d\r\n", hh, mm, ss);
                UART_PutStrNB(UART0_BASE, (const uint8_t *)buf);
                return;
            }
        }
        UART_PutStrNB(UART0_BASE, (const uint8_t *)"ERROR: Invalid time format. Use SET TIME HH:MM:SS\r\n");
        return;
    }

    /* SET DATE YY-MM-DD */
    if (TokenMatch(0, "SET") && token_count >= 4 && TokenMatch(1, "DATE")) {
        dlen = 0;
        for (ti = 2; ti < token_count && dlen < 15; ti++) {
            for (ci = 0; ci < tokens[ti].len && dlen < 15; ci++)
                datebuf[dlen++] = (char)tokens[ti].str[ci];
        }
        datebuf[dlen] = '\0';
        if (sscanf(datebuf, "%u-%u-%u", &ty, &tm, &td) == 3) {
            if (ty <= 99) ty += 2000;
            if (ty >= 2000 && ty <= 2099 && tm >= 1 && tm <= 12 && td >= 1 && td <= 31) {
                year = (uint16_t)ty; month = (uint8_t)tm; day = (uint8_t)td;
                FillDisplayBuffer();
                Hibernate_SaveTime();
                orig_year = year; orig_month = month; orig_day = day;
                sprintf(buf, "Date set: %02d-%02d-%02d\r\n", year % 100, month, day);
                UART_PutStrNB(UART0_BASE, (const uint8_t *)buf);
                return;
            }
        }
        UART_PutStrNB(UART0_BASE, (const uint8_t *)"ERROR: Invalid date format. Use SET DATE YY-MM-DD\r\n");
        return;
    }

    /* SET ALARM TIME HH:MM:SS */
    if (TokenMatch(0, "SET") && token_count >= 5 && TokenMatch(1, "ALARM") && TokenMatch(2, "TIME")) {
        alen = 0;
        for (ti = 3; ti < token_count && alen < 15; ti++) {
            for (ci = 0; ci < tokens[ti].len && alen < 15; ci++)
                albuf[alen++] = (char)tokens[ti].str[ci];
        }
        albuf[alen] = '\0';
        if (sscanf(albuf, "%u:%u:%u", &ah, &am, &as) == 3) {
            if (ah <= 23 && am <= 59 && as <= 59) {
                alm_hh = (int8_t)ah; alm_mm = (int8_t)am; alm_ss = (int8_t)as;
                orig_alm_hh = alm_hh; orig_alm_mm = alm_mm; orig_alm_ss = alm_ss;
                sprintf(buf, "Alarm set: %02d:%02d:%02d\r\n", alm_hh, alm_mm, alm_ss);
                UART_PutStrNB(UART0_BASE, (const uint8_t *)buf);
                return;
            }
        }
        UART_PutStrNB(UART0_BASE, (const uint8_t *)"ERROR: Invalid alarm format. Use SET ALARM TIME HH:MM:SS\r\n");
        return;
    }

    /* Unknown command */
    UART_PutStrNB(UART0_BASE, (const uint8_t *)
        "ERROR: Unknown command. Type ? for help.\r\n"
        "Commands are case-insensitive and space-tolerant.\r\n");
}

/* ============================================================================
 * Interrupt Handlers
 * ============================================================================ */
void SysTick_Handler(void) {
    uint8_t i, dim;
    bool any_button_pressed;

    g_system_tick++;

    if (g_system_tick % V_T2ms == 0)   clock2ms_flag   = true;
    if (g_system_tick % V_T300ms == 0) clock300ms_flag = true;
    if (g_system_tick % V_T500ms == 0) clock500ms_flag = true;
    if (g_system_tick % V_T900ms == 0) clock900ms_flag = true;

    if (g_system_tick % V_T1s == 0) {
        clock1s_flag = true;
        ss++;
        if (ss >= 60) { ss = 0; mm++;
            if (mm >= 60) { mm = 0; hh++;
                if (hh >= 24) { hh = 0; day++;
                    dim = DaysInMonth(month, year);
                    if (day > dim) { day = 1; month++;
                        if (month > 12) { month = 1; year++; }
                    }
                }
            }
        }
        Hibernate_SaveTime();
        if (current_mode != MODE_FLOWING) {
            mode_timeout_timer++;
            if (mode_timeout_timer >= (MODE_TIMEOUT_MS / 1000)) {
                mode_timeout_flag = true;
                mode_timeout_timer = 0;
            }
        }
    }

    /*
     * Button debounce — runs every 1 ms.
     * raw_key_value is updated by the main loop (no I2C in ISR).
     */
    any_button_pressed = false;
    for (i = 0; i < 8; i++) {
        uint8_t mask = (uint8_t)(1 << i);
        bool pressed_now = ((raw_key_value & mask) == 0);

        if (pressed_now) {
            any_button_pressed = true;
            if (key_debounce_timer[i] < DEBOUNCE_TIME_MS) {
                key_debounce_timer[i]++;
                if (key_debounce_timer[i] == DEBOUNCE_TIME_MS) {
                    key_states[i] = true;
                    key_press_start_time[i] = g_system_tick;
                    key_long_press_timer[i] = 0;
                }
            }
            if (key_states[i]) {
                key_long_press_timer[i]++;
                if (key_long_press_timer[i] == LONG_PRESS_TIME_MS) {
                    key_long_press_event[i] = true;
                }
                if (i == 5 && key_long_press_timer[i] >= LONG_PRESS_TIME_MS &&
                    (key_long_press_timer[i] - LONG_PRESS_TIME_MS) % REPEAT_PRESS_TIME_MS == 0) {
                    key_repeat_press_event[i] = true;
                }
            }
        } else {
            if (key_states[i]) {
                uint32_t duration = g_system_tick - key_press_start_time[i];
                if (duration >= DEBOUNCE_TIME_MS && duration < LONG_PRESS_TIME_MS) {
                    key_short_press_event[i] = true;
                }
            }
            key_debounce_timer[i] = 0;
            key_states[i] = false;
            key_long_press_timer[i] = 0;
        }
    }

    /* Centralized timeout reset: any button activity resets the timer */
    if (any_button_pressed && current_mode != MODE_FLOWING) {
        mode_timeout_timer = 0;
    }
}

void UART0_Handler(void) {
    uint32_t status = UARTIntStatus(UART0_BASE, true);
    UARTIntClear(UART0_BASE, status);

    while (UARTCharsAvail(UART0_BASE)) {
        uint8_t ch = UARTCharGetNonBlocking(UART0_BASE);
        if (ch & 0x80) {
            uart_fullwidth_detected = true;
        }
        if (ch != '\r' && ch != '\n') {
            if (uart_rx_len < (UART_RX_BUF_SIZE - 1)) {
                uart_rx_buf[uart_rx_len++] = ch;
            }
        } else {
            uart_rx_buf[uart_rx_len] = '\0';
            cmd_state = 1;
            uart_rx_len = 0;
        }
    }
}

/* ============================================================================
 * Main
 * ============================================================================ */
int main(void) {
    uint8_t i;

    ui32SysClock = SysCtlClockGet();

    I2C0_Init();
    Hibernate_Init();
    SysTick_Init();
    UART0_Init();
    PWM_Init();

    for (i = 0; i < 8; i++) {
        key_debounce_timer[i] = 0;
        key_press_start_time[i] = 0;
        key_long_press_timer[i] = 0;
        key_states[i] = false;
        key_short_press_event[i] = false;
        key_long_press_event[i] = false;
        key_repeat_press_event[i] = false;
    }

    FillDisplayBuffer();

    IntMasterEnable();

    while (1) {
        /* I2C button read — in main loop, NOT ISR (avoids race with display I2C) */
        if (clock2ms_flag) {
            raw_key_value = I2C0_ReadByte(TCA6424_I2CADDR, TCA6424_INPUT_PORT0);
        }

        /* Boot screen phase advance on 500ms tick */
        if (init_flag && clock500ms_flag) {
            clock500ms_flag = false;
            AdvanceBootPhase();
        }

        if (!init_flag) {
            CheckAlarm();
            ProcessButtonEvents();

            /* Handle auto-repeat for SW6 */
            if (key_repeat_press_event[5]) {
                key_repeat_press_event[5] = false;
                key_short_press_event[5] = true;
                ProcessButtonEvents();
            }

            if (mode_timeout_flag) {
                HandleModeTimeout();
            }

            if (clock1s_flag) {
                clock1s_flag = false;
                FillDisplayBuffer();
            }

            if (clock2ms_flag) {
                clock2ms_flag = false;
                Update7SegDisplay();
            }

            if (current_mode == MODE_FLOWING && shifting && disp_on) {
                if (!shift_speed && clock500ms_flag) {
                    clock500ms_flag = false;
                    UpdateDisplayShift();
                } else if (shift_speed && clock300ms_flag) {
                    clock300ms_flag = false;
                    UpdateDisplayShift();
                }
            }
        } else {
            /* During boot, still run the 2ms display multiplexer */
            if (clock2ms_flag) {
                clock2ms_flag = false;
                Update7SegDisplay();
            }
            /* Also clear unused flags during boot to prevent stale events */
            if (clock300ms_flag) clock300ms_flag = false;
            if (clock1s_flag)    clock1s_flag    = false;
        }

        ProcessUartCommand();
    }
}
