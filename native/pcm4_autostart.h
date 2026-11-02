#ifndef PCM4_AUTOSTART_H
#define PCM4_AUTOSTART_H
/* Starts a detached waiter thread; never forks inside a loader constructor. */
int pcm4_autostart_request(void);
#endif
