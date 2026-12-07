#ifndef AP01_APP_POWER_API_H
#define AP01_APP_POWER_API_H
#include "app_abi.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AP01_POWER_SERVICE_VERSION 1u
#define AP01_POWER_MAX_PORTS       4u

/* Semantic availability flags in Ap01PowerSnapshot.flags */
#define AP01_POWER_FLAG_ELECTRICAL UINT32_C(1) /* mV / mA / tier live runtime available */
#define AP01_POWER_FLAG_PROTOCOL   UINT32_C(2) /* protocol / untruncated negotiated_cw available */
#define AP01_POWER_FLAG_SUMMARY    UINT32_C(4) /* total_power_dw / per-port summary available */

enum {
    AP01_PROTO_NONE = 0,
    AP01_PROTO_5V_1 = 1,
    AP01_PROTO_5V   = 2,
    AP01_PROTO_QC   = 3,
    AP01_PROTO_AFC  = 4,
    AP01_PROTO_FCP  = 5,
    AP01_PROTO_SCP  = 6,
    AP01_PROTO_PD   = 7,
    AP01_PROTO_PPS  = 8,
    AP01_PROTO_MI   = 9,
    AP01_PROTO_UFCS = 10,
    AP01_PROTO_MAX  = 11,
    AP01_PROTO_AVS  = 12
};

enum {
    AP01_POWER_MODE_UNKNOWN     = 0,
    AP01_POWER_MODE_AI          = 1,
    AP01_POWER_MODE_SINGLE_FAST = 2,
    AP01_POWER_MODE_BALANCED    = 3,
    AP01_POWER_MODE_CUSTOM      = 4
};

typedef struct Ap01PowerPort {
    uint16_t voltage_mv;       /* Live port voltage in 1 mV units */
    uint16_t current_ma;       /* Live port current in 1 mA units */
    uint16_t status_flags;     /* Raw runtime status flags (ROM-specific best-effort) */
    uint16_t power_dw;         /* Rounded port output power in 0.1 W units */
    uint16_t negotiated_cw;    /* Negotiated power cap in 0.01 W units (untruncated) */
    uint16_t allocated_cap_dw; /* Allocated per-port power cap in 0.1 W (0 = off/unallocated) */
    uint16_t remote_vid;       /* Connected device's USB-PD vendor ID (0 = unavailable) */
    uint16_t remote_pid;       /* Product ID, valid when remote_vid is nonzero */
    uint8_t  connected;        /* Non-zero when port is connected / active */
    uint8_t  protocol;         /* Negotiated protocol code (AP01_PROTO_*) */
    uint8_t  protocol_sub;     /* Sub-protocol / PDO info byte */
    uint8_t  anxin_mode;       /* AnXin charging mode flag */
    uint8_t  power_cap_tier;   /* Per-port allocated cap tier code (0..23 -> 0..140 W) */
    uint8_t  reserved[3];
} Ap01PowerPort;

typedef struct Ap01PowerSnapshot {
    uint32_t struct_bytes;     /* Caller sets sizeof(Ap01PowerSnapshot) */
    uint32_t flags;            /* Bitmask of AP01_POWER_FLAG_* */
    uint16_t total_power_dw;   /* Live total output power in 0.1 W units */
    uint16_t avg_power_dw;     /* 5-minute rolling average power in 0.1 W units */
    uint16_t charger_pid;      /* Charging base USB/MCU PID */
    uint8_t  port_count;       /* Valid port entries populated (<= AP01_POWER_MAX_PORTS) */
    uint8_t  power_mode;       /* AP01_POWER_MODE_* (0 = unknown, 1..4 = active mode) */
    uint8_t  charger_model;    /* Base charger model (1=TA1208, 2=TA1408, etc.) */
    int8_t   usbc_temp_c;      /* USB-C NTC temperature in signed Celsius (-20..+125) */
    int8_t   pogo_temp_c;      /* Pogo-pin NTC temperature in signed Celsius (-20..+125) */
    uint8_t  reserved;
    Ap01PowerPort ports[AP01_POWER_MAX_PORTS]; /* 0:C1, 1:C2, 2:C3, 3:USB-A */
} Ap01PowerSnapshot;

typedef struct Ap01DeviceSettings {
    uint32_t struct_bytes;       /* Caller sets sizeof(Ap01DeviceSettings) */
    uint8_t  backlight;          /* LCD backlight level (0..100) */
    uint8_t  buzzer_enabled;     /* Buzzer beep enabled flag (0/1) */
    uint8_t  screen_saver_mode;  /* Screen saver mode enum */
    uint8_t  screen_saver_time;  /* Screen saver slide interval */
    uint8_t  screen_power_theme; /* Power screen theme (0055 screen_power_mode) */
    uint8_t  screen_saver_param; /* Screen saver slide bitmask */
    uint8_t  anxin_switch[2];    /* C1 / C2 AnXin switches */
    uint8_t  port_switch[4];     /* C1 / C2 / C3 / USB-A port switches */
} Ap01DeviceSettings;

/* Obtained via api->query_service(app_ctx, AP01_SERVICE_POWER, 1u, &ops, sizeof(ops)).
 * snapshot() and settings() must be called on the platform UI executor. */
typedef struct Ap01PowerOps {
    void *context;
    int32_t (*snapshot)(void *, Ap01PowerSnapshot *);
    int32_t (*settings)(void *, Ap01DeviceSettings *);
    uint32_t reserved;
} Ap01PowerOps;

#ifdef __cplusplus
}
#endif

#if defined(__riscv) && __riscv_xlen == 32
#ifdef __cplusplus
#define AP01_POWER_ASSERT static_assert
#else
#define AP01_POWER_ASSERT _Static_assert
#endif
AP01_POWER_ASSERT(sizeof(Ap01PowerPort) == 24, "power port layout");
AP01_POWER_ASSERT(sizeof(Ap01PowerSnapshot) == 116, "power snapshot layout");
AP01_POWER_ASSERT(sizeof(Ap01DeviceSettings) == 16, "device settings layout");
AP01_POWER_ASSERT(sizeof(Ap01PowerOps) == 16, "power ops layout");
#undef AP01_POWER_ASSERT
#endif

#endif
