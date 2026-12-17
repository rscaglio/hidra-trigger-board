#pragma once



//    FIRMWARE

#define FW_VERSION          "3.1"



//    SERIAL

#define SERIAL_BAUD         115200



//    DS1023 PINS (serial programming)

#define PIN_LE              7
#define PIN_D               8
#define PIN_CLK             9



//    DAC CALIBRATION  (Bits = m * mV + q)

#define CAL_M_CH0    3.271107f
#define CAL_Q_CH0    -2.477587f

#define CAL_M_CH1    3.282025f
#define CAL_Q_CH1    2.668580f

#define CAL_M_CH2    3.275388f
#define CAL_Q_CH2    -0.645291f


//    DELAY LINE CALIBRATION  (Bits = m * ns + q)

#define DELAY_M      0.976599f
#define DELAY_Q      -24.505136f


//    THRESHOLD LIMITS in mV (requests outside this range are rejected)

// Minimum settable threshold (noise floor)
#define MIN_THRESHOLD_MV    30.0f
// Maximum settable threshold (DAC full scale: >= 1244 mV on all channels)
#define MAX_THRESHOLD_MV    1240.0f



//    DELAY LIMITS in ns (requests outside this range are rejected)
//    With the calibration above: code 0 -> 24.8 ns, code 255 -> 284.8 ns

#define MIN_DELAY_NS        25.0f
#define MAX_DELAY_NS        284.8f



//    DEFAULT SETTINGS
//    Used only when the EEPROM is empty or invalid (first boot, new layout)

#define DEFAULT_THRESHOLD_MV  MIN_THRESHOLD_MV
#define DEFAULT_DELAY_NS      MIN_DELAY_NS



//    DS1023 power-up time before programming (form datasheet: tPU = 100 ms)

#define DS1023_POWERUP_MS   100



//    EEPROM start address of the saved settings

#define EEPROM_ADDR         0
