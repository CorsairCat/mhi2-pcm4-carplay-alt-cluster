/* Test doubles for the stock symbols spatial103.c resolves at run time:
 * a tiny property-list object model, the HTTP answer calls, the data socket,
 * the session clock, the stock stream calls, libnvaudio, the dio route
 * callbacks and the AAC decoder. Host only (32-bit, like the unit). */
#ifndef SPATIAL103_STUBS_H
#define SPATIAL103_STUBS_H
#include <stdint.h>
typedef struct obj obj;
void *CFStringCreateWithCString(void *, const char *, unsigned);
void *CFDictionaryCreateMutable(void *, long, const void *, const void *);
void *CFArrayCreateMutable(void *, long, const void *);
void CFArrayAppendValue(void *, const void *);
void CFDictionarySetValue(void *, const void *, const void *);
void CFDictionarySetInt64(void *, const void *, int64_t);
void *CFDictionaryGetValue(const void *, const void *);
int64_t CFDictionaryGetInt64(const void *, const void *, int *);
long CFArrayGetCount(const void *);
void *CFArrayGetValueAtIndex(const void *, long);
void *stub_data(const void *bytes, long length);
int64_t stub_number(const void *number);
extern const char kCFLDictionaryKeyCallBacksCFLTypes, kCFLDictionaryValueCallBacksCFLTypes, kCFLArrayCallBacksCFLTypes;
extern const void *kCFLBooleanTrue;
int AudioStreamPrepare(void *stream);
void AudioStreamStop(void *stream, unsigned char drain);
struct stub_state {
    unsigned mutations;                 /* every dictionary/array change */
    int reply_status, replies; void *reply_dict;
    int real_port;
    int prepare_calls, stop_calls, device_open_at_prepare;
    int nv_open, nv_opens, nv_closes, nv_max_channels;
    unsigned nv_channels, nv_rate, nv_bytes, nv_mask, nv_writes, nv_meta_rate;
    char nv_name[16];
    int16_t nv_first[12];               /* first samples of the last write */
    int type_calls, type_last, down_calls;
    int no_aac;
};
extern struct stub_state stub;
#endif
