============================================================
  Digital Clock Project — readme.txt
  S800 Board (TI TM4C1294NCPDT)
============================================================

Name:   [YOUR NAME HERE]
Student ID: 524031910772
Date:   2026-05-25

============================================================
  Serial Communication Protocol
============================================================

1. Hardware Configuration
-------------------------
  Interface:  UART0 (USB Virtual COM Port)
  Pins:       PA0 (RX), PA1 (TX)
  Baud Rate:  115200 bps
  Data Bits:  8
  Stop Bits:  1
  Parity:     None
  Flow Control: None

2. General Rules
----------------
  - All commands are case-insensitive.
    Example: "GET TIME", "get time", "gEt TiMe" are all valid.

  - Commands are space-tolerant — any number of spaces between
    words is accepted.
    Example: "GET   TIME" and "GET TIME" are equivalent.

  - Commands WITHOUT spaces between words will be rejected
    with a specific error hint.
    Example: "GETTIME" → ERROR: "Commands require spaces between
    words. Did you mean 'GET TIME'?"

  - Full-width (full-angle) characters are NOT accepted. If
    detected, the system responds with a specific error message.
    Example: "ＧＥＴ　ＴＩＭＥ" (full-width) →
    ERROR: "Full-width (full-angle) characters detected."

  - Every command must end with a carriage return (\r, Enter key).

  - Unknown commands receive an error response with a hint to
    type ? for help.

3. Command List
---------------

3.1 INIT CLOCK
    Description: Reset the clock to default values.
    Format:      INIT CLOCK
    Response:    "Clock initialized."
    Default:     Time = 00:00:00, Date = 26-05-25 (2026-05-25),
                 Alarm = not set

3.2 SET TIME HH:MM:SS
    Description: Set the current time.
    Format:      SET TIME HH:MM:SS
    Example:     SET TIME 15:29:59
    Constraints: HH = 00–23, MM = 00–59, SS = 00–59
    Response:    "Time set: 15:29:59"
    Error:       "ERROR: Invalid time format. Use SET TIME HH:MM:SS"

3.3 SET DATE YY-MM-DD
    Description: Set the current date.
    Format:      SET DATE YY-MM-DD
    Example:     SET DATE 26-05-25
    Constraints: YY = 00–99 (mapped to 20YY),
                 MM = 01–12, DD = 01–31
    Response:    "Date set: 26-05-25"
    Error:       "ERROR: Invalid date format. Use SET DATE YY-MM-DD"

3.4 SET ALARM TIME HH:MM:SS
    Description: Set the alarm time.
    Format:      SET ALARM TIME HH:MM:SS
    Example:     SET ALARM TIME 07:30:00
    Constraints: HH = 00–23, MM = 00–59, SS = 00–59
    Response:    "Alarm set: 07:30:00"
    Error:       "ERROR: Invalid alarm format. Use SET ALARM TIME HH:MM:SS"

3.5 GET TIME
    Description: Query current time.
    Format:      GET TIME
    Response:    "TIME: 15:29:59"

3.6 GET DATE
    Description: Query current date.
    Format:      GET DATE
    Response:    "DATE: 26-05-25"

3.7 GET ALARM
    Description: Query alarm setting.
    Format:      GET ALARM
    Response:    "ALARM: 07:30:00" or "ALARM: not set"

3.8 ? or HELP
    Description: Show available commands and usage hints.
    Format:      ?   or   HELP
    Response:    Full command list with descriptions.

4. Error Handling
-----------------
  Error scenarios and their responses:

  a) Unknown command → "ERROR: Unknown command. Type ? for help."
  b) Missing spaces (e.g., GETTIME) → "ERROR: Commands require
     spaces between words. Example: 'GET TIME' not 'GETTIME'."
  c) Full-width characters → "ERROR: Full-width (full-angle)
     characters detected. Please use half-width ASCII only."
  d) Invalid time/date format → Format-specific error with hint.

============================================================
  Local Control (8 Buttons)
============================================================

  SW1 — Short press: Toggle scroll direction (left / right)
  SW2 — Short press: Toggle scroll speed (slow 500ms / fast 300ms)
  SW3 — Short press: Pause / resume scrolling
  SW4 — Short press: Abandon changes, revert to original values
  SW5 — Short press: Apply temp values / show alarm display
  SW6 — Short press: Increment currently selected field
         Long press (3s): Auto-repeat increment every 200ms
  SW7 — Short press: Cycle setting field (year→month→day or
         hour→minute→second or alarm hour→alarm minute→alarm second)
  SW8 — Short press: Cycle through setting modes
         (Flowing → Date Set → Time Set → Alarm Set → Flowing)
         Long press (3s): Save all settings permanently

============================================================
  Display
============================================================

  Flowing Mode: 8-digit scrolling display showing date and time.
    Format: YYYY.MM.DD HH.MM.SS
    Scrolls left or right at 500ms (slow) or 300ms (fast).

  Setting Modes: Selected field blinks at 500ms on/off.
    Date Set: YYYY.MM.DD
    Time Set: HH.MM.SS (left and right digits blank)
    Alarm Display: AL HH.MM.SS (or AL xx.xx.xx if not set)

  Boot Screen: Startup sequence (~4.5 seconds)
    1. All segments + LEDs ON → OFF → ON (blink)
    2. Last 8 digits of student ID → OFF → ON (blink)
    3. Name pinyin in 7-seg → OFF → ON (blink)

============================================================
  Auxiliary Features
============================================================

  LEDs: 8 LEDs (PCA9557) mirror the 7-seg digit select signals
    (complementary), providing a visual bar that sweeps across
    during multiplexed display.

  Buzzer: PWM output on PK5 (M0PWM7) at 500 Hz triggers when
    the alarm time matches. Any button press silences the alarm.

  RTC: Hibernate module RTC saves time on each second tick.
    On reboot, elapsed time is computed and the clock advances
    automatically. Drift < 1–2 seconds across reboots.
