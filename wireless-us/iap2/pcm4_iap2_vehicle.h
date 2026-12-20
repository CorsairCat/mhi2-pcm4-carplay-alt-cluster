/* pcm4-iap2-vehicle: shared snapshot format and pure helpers (see the .c file). */
#ifndef PCM4_IAP2_VEHICLE_H
#define PCM4_IAP2_VEHICLE_H

#include <stddef.h>
#include <stdint.h>

#define PV_MAGIC "PVD1"
#define PV_FILE_LEN 18u                 /* "PVD1" + 14-byte CMD_VEHICLE payload */
#define PV_DEFAULT_FILE "/tmp/pcm4-vehicle.bin"

#define PV_VALID_SPEED 0x01
#define PV_VALID_GEAR 0x02
#define PV_VALID_RANGE 0x04
#define PV_VALID_TEMP 0x08
#define PV_VALID_WARNING 0x10

#define PV_GEAR_DRIVE 1
#define PV_GEAR_REVERSE 2
#define PV_GEAR_NEUTRAL 3
#define PV_GEAR_PARK 4

#define PV_POLL_MS 200u
#define PV_PASCD_SPAN_MS 900u
#define PV_MAX_SAMPLES 10u
#define PV_STATUS_REPEAT_MS 10000u
#define PV_REFUSED_BACKOFF_MS 10000u

typedef struct {
    uint8_t valid;
    uint16_t speed_cms;
    uint8_t gear;
    uint16_t range_km;
    int16_t temp_dc;
    uint8_t warn;
    uint32_t stamp;
} pv_state_t;

typedef struct {
    uint64_t t_ms;
    uint32_t speed_mms;
    uint8_t gear;
} pv_sample_t;

int pv_parse(const uint8_t *buf, size_t len, pv_state_t *out);
int pv_temp_c(int16_t dc);
size_t pv_status_pairs(const pv_state_t *s, char keys[3][12], char values[3][12]);
int pv_status_differs(const pv_state_t *a, const pv_state_t *b);
size_t pv_format_pascd(char *out, size_t out_max, const pv_sample_t *s, size_t n);

#endif
