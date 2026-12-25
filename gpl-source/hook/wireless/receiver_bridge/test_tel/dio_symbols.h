/* Host stand-in for the per-firmware symbol table (test only). */
#ifndef NP_TEST_DIO_SYMBOLS_H
#define NP_TEST_DIO_SYMBOLS_H
#include <stdint.h>
struct dio_symbols {
    uintptr_t np_track, np_playback, np_elapsed, np_resolve_listener,
              np_track_payload, np_playback_payload,
              tel_phone_payload, tel_phone, tel_call_payload, tel_call;
};
const struct dio_symbols *dio_symbols(void);
#endif
