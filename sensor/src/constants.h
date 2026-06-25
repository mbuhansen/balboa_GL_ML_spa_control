// FB06 command frame (9 bytes):
//   [0]    0xFB          start byte
//   [1]    0x06          length
//   [2]    0x03 or 0x43  destination / device class
//   [3]    0x45 or 0x43  device type (0x45=panel, 0x43=jets)
//   [4]    0x0E or 0x06  command category
//   [5]    0x00          always zero
//   [6]    cmd           command code (bit per button)
//   [7]    0xFF ^ cmd    one's complement of cmd
//   [8]    checksum      (algorithm not yet confirmed)
#define COMMAND_UP          "fb0603450e0001fe66"
#define COMMAND_DOWN        "fb0603450e0002fd50"
//#define COMMAND_TOGGLE      "fb066666666609f6c2"
#define COMMAND_TIME        "fb0664d4060003fc76"
#define COMMAND_CHANGE_MODE "fb0603450e0004fb3c"
#define COMMAND_AUX         "fb0603450e000af5c0"
#define COMMAND_JET1        "fb060343060006f9a2" // TODO: fix me - swapped to tmjo's panel as mine was one char short in my notes
#define COMMAND_JET2        "fb060343060007f8b0" // TODO: fix me - swapped to tmjo's panel as mine was one char short in my notes
#define COMMAND_EMPTY       "fb0603450e0000ff74"
#define COMMAND_LIGHT       "fb0603450e0009f6f6"

// Std;Eco;Sleep
#define MODE_IDX_STD 0
#define MODE_IDX_ECO 1
#define MODE_IDX_SLP 2

#ifdef PUMP1_DUAL_SPEED
#define PUMP1_STATE_HIGH 2
#else
#define PUMP1_STATE_HIGH 1
#endif 

#ifdef PUMP2_DUAL_SPEED
#define PUMP2_STATE_HIGH 2
#else
#define PUMP2_STATE_HIGH 1
#endif 

#ifdef AUX_DUAL_SPEED
#define AUX_STATE_HIGH 2
#else
#define AUX_STATE_HIGH 1
#endif 

#define STATUS_BOOT 0
#define STATUS_WIFI 2
#define STATUS_OK 1
#define STATUS_WAITING_DATA 3
#define STATUS_WAITING_PANEL 4
