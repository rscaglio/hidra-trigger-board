 HiDRa trigger board update firmware 3.1 and C++ logger
 User manual

The Arduino firmware works like the previous version, with these updates:

1. All settable parameters (3 thresholds and the Fast Gate delay) are saved in the Arduino EEPROM. At every power-up or reset the board restores the last saved values. If the EEPROM is empty or corrupted, the board starts with the default values (30 mV, 25 ns) and reports it in the log.

2. The 3 thresholds can be set all together, or one or two at a time; the channels that are not named keep their current value.

3. New command S to show the current parameters.

4. Every input is checked: a non-numeric value, a value out of range or a wrong channel gives an ERROR and nothing is changed on the board.

5. After every change the board prints a LOG line with all the parameters, which the C++ logger saves to a file with date and time.

--------------------------------------------------------------------------------
 1. COMMANDS
--------------------------------------------------------------------------------

Serial port speed: 115200 baud.

  T 100 200 300      set all 3 thresholds in mV (order CH0 CH1 CH2)
  T0 50              set only CH0
  T0 50 T2 120       set CH0 and CH2, CH1 unchanged
  D 50               set the Fast Gate delay in ns
  S                  show the current parameters

Rules:
  - Channels are T0, T1, T2 (same numbering as CH0, CH1, CH2 in the log).
  - Thresholds: 30 to 1240 mV. Delay: 25 to 284.8 ns.
    (limits defined in config.h)
  - Use the decimal point: 50.5, not 50,5.
  - The value printed after a command (e.g. 100.1 mV for 100 mV, 49.7 ns for
    50 ns) is the value actually applied, after conversion to DAC/DS1023
    codes with the calibration in config.h.
  - ERROR means nothing has changed: type the command again.
  - T or D can also be sent alone, with the values on the next line.

The firmware also works without the logger (e.g. with the Arduino IDE Serial
Monitor): EEPROM saving and restoring work the same way, but the LOG lines are
only printed on the screen and not saved to a file.


--------------------------------------------------------------------------------
 2. C++ LOGGER (ttcb_logger)
--------------------------------------------------------------------------------

Build (once, in the folder that contains ttcb_logger.cpp):

  g++ -std=c++17 -Wall -O2 ttcb_logger.cpp -o ttcb_logger

How to use it:

1. Find the serial port of the Arduino:
     macOS:  ls /dev/cu.usbmodem*
     Linux:  ls /dev/serial/by-id/    
             or ls /dev/ttyACM*
   On Linux the user must be in the dialout group (only once):
     sudo usermod -aG dialout $USER    then log out and log in again

2. Launch the logger followed by the serial port and, optionally, the name
   of the log file:
     ./ttcb_logger /dev/cu.usbmodem11201
     ./ttcb_logger /dev/cu.usbmodem11201 my_log.txt
   Without the second argument the log is saved as ttcb_log.txt in the folder from which the logger is launched.
   The file is never overwritten: new lines are added at the end.

3. Wait for the board: opening the port resets the Arduino, which restarts and prints its BOOT line (about 2 s). If no BOOT line arrives within 3 s, the logger sends S by itself. Then the prompt > appears.

4. Type the commands of section 1 and press Enter.

5. Type quit (or Ctrl-D) to close the logger. The parameters stay saved in
   the board.

Notes:
  - Only one program at a time can use the port: close the Arduino Serial
    Monitor before launching the logger ("Resource busy" error otherwise).
  - Opening the port resets the Arduino; closing it does not. The thresholds
    and the delay are rewritten with the same saved values at every reset.
  - Every line from the board is shown on the screen; only the lines that
    start with LOG; are written to the file.


--------------------------------------------------------------------------------
 3. LOG FILE
--------------------------------------------------------------------------------

One line per event. Each line is the date and time of the PC followed by the LOG line sent by the board. Every line always contains ALL the parameters, not only the changed ones: the configuration at a given time is the last line before that time.

Format (one single line in the file):

  <date and time>;LOG;EVENT=<event>;SRC=<source>;FW=<version>;
  CH0_mV=<mV>;CH1_mV=<mV>;CH2_mV=<mV>;DELAY_ns=<ns>;
  CH0_code=<code>;CH1_code=<code>;CH2_code=<code>;DELAY_code=<code>;
  DAC=<status>;EEPROM=<status>

Example:

  2026-12-15T10:42:07+0100;LOG;EVENT=BOOT;SRC=EEPROM;FW=3.1;CH0_mV=100.1;CH1_mV=200.0;CH2_mV=300.0;DELAY_ns=49.7;CH0_code=325;CH1_code=659;CH2_code=982;DELAY_code=24;DAC=OK;EEPROM=OK
  2026-12-15T10:43:15+0100;LOG;EVENT=SET_THRESHOLDS;SRC=CMD;FW=3.1;CH0_mV=60.1;CH1_mV=200.0;CH2_mV=119.9;DELAY_ns=49.7;CH0_code=194;CH1_code=659;CH2_code=392;DELAY_code=24;DAC=OK;EEPROM=OK

Fields:

  date and time  date and time of the PC with time zone,
                 YYYY-MM-DDThh:mm:ss+hhmm (e.g. +0100 = Italian winter time)

  LOG            marker of a log line

  EVENT          what happened:
                   BOOT            the board has started (power-up or reset,
                                   also every time the port is opened)
                   SET_THRESHOLDS  thresholds changed with a T command
                   SET_DELAY       delay changed with a D command
                   STATUS          answer to the S command
                   ERR_DAC         the DAC did not answer while being written

  SRC            where the values come from:
                   EEPROM          restored from the EEPROM at BOOT
                   DEFAULT         EEPROM empty or not valid: default values
                                   used at BOOT
                   CMD             set by a command
                   RAM             current values (S command)

  FW             firmware version (FW_VERSION in config.h)

  CH0_mV         threshold of channel 0, 1 and 2 in mV (1 decimal)
  CH1_mV
  CH2_mV

  DELAY_ns       Fast Gate delay in ns (1 decimal)

  CH0_code       code written to the DAC7574 for channel 0, 1 and 2
  CH1_code       (0 to 4095)
  CH2_code

  DELAY_code     code written to the DS1023 (0 to 255)

  DAC            OK     the DAC answers on the I2C bus (acknowledge system)
                 NOACK  the DAC does not answer: check cable and supply

  EEPROM         OK     the EEPROM contains exactly the current values
                 FAIL   the current values are NOT saved: they will be lost
                        at the next reset

Notes:
  - The codes are what is really written to the hardware. The values in mV and ns are computed from the codes with the calibration constants in config.h: when the calibration changes, the same code gives slightly different mV/ns values. For future calibration updates, change FW_VERSION so that the log shows which calibration was in use.
  
  - Commands with errors (ERROR) are not written to the log, because they do not change anything on the board. Only ERR_DAC, a hardware problem, is.

