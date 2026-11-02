/* Scoped to a manually invoked read-only dmdt child. No service hooks. */
#include <stdio.h>
static void __attribute__((constructor)) pcm4_diag_unbuffer_stdout(void)
{
    if (setvbuf(stdout,NULL,_IONBF,0))
        fputs("PCM4 dmdt capture: stdout buffering setup FAILED\n",stderr);
    else
        fputs("PCM4 dmdt capture: stdout unbuffered\n",stderr);
}
