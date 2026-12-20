/* Host test: cc -DPV_NO_MAIN -I. test_pcm4_iap2_vehicle.c pcm4_iap2_vehicle.c */
#include "pcm4_iap2_vehicle.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void snapshot(uint8_t *b, uint8_t valid, uint16_t cms, uint8_t gear, uint16_t km, int16_t dc,
                     uint8_t warn, uint32_t ms)
{
    memcpy(b, "PVD1", 4);
    b[4] = 1; b[5] = valid; b[6] = cms & 255; b[7] = cms >> 8; b[8] = gear;
    b[9] = km & 255; b[10] = km >> 8; b[11] = (uint16_t)dc & 255; b[12] = (uint16_t)dc >> 8;
    b[13] = warn; b[14] = ms & 255; b[15] = ms >> 8; b[16] = ms >> 16; b[17] = ms >> 24;
}

int main(void)
{
    uint8_t b[18];
    pv_state_t s, t;
    char k[3][12], v[3][12], out[200];
    pv_sample_t samples[2] = { { 1000, 13890, PV_GEAR_DRIVE }, { 1500, 14000, PV_GEAR_DRIVE } };

    snapshot(b, 0x1f, 1389, PV_GEAR_DRIVE, 412, -35, 0, 0x01020304);
    assert(pv_parse(b, sizeof(b), &s));
    assert(s.valid == 0x1f && s.speed_cms == 1389 && s.range_km == 412 && s.temp_dc == -35);
    assert(s.stamp == 0x01020304u);
    assert(!pv_parse(b, 17, &s + 0) || 0);
    b[0] = 'X';
    assert(!pv_parse(b, sizeof(b), &t));
    b[0] = 'P';

    assert(pv_temp_c(-35) == -4 && pv_temp_c(-34) == -3 && pv_temp_c(215) == 22 && pv_temp_c(0) == 0);
    assert(pv_status_pairs(&s, k, v) == 3);
    assert(!strcmp(k[0], "range") && !strcmp(v[0], "412"));
    assert(!strcmp(k[1], "outsidetemp") && !strcmp(v[1], "-4"));
    assert(!strcmp(k[2], "rangewarn") && !strcmp(v[2], "false"));

    t = s;
    t.temp_dc = -36;                       /* same whole degree */
    assert(!pv_status_differs(&s, &t));
    t.range_km = 411;
    assert(pv_status_differs(&s, &t));
    t = s;
    t.valid &= (uint8_t)~PV_VALID_TEMP;
    assert(pv_status_differs(&s, &t));
    assert(pv_status_pairs(&t, k, v) == 2 && !strcmp(k[1], "rangewarn"));

    assert(pv_format_pascd(out, sizeof(out), samples, 2) > 0);
    assert(!strncmp(out, "$PASCD,1.000,C,D,0,2,0.00,13.890,0.50,14.000*40", 47));
    assert(pv_format_pascd(out, 20, samples, 2) == 0);
    samples[1].gear = PV_GEAR_REVERSE;
    pv_format_pascd(out, sizeof(out), samples, 2);
    assert(!strncmp(out, "$PASCD,1.000,C,R,", 17));
    puts("pcm4_iap2_vehicle: ok");
    return 0;
}
