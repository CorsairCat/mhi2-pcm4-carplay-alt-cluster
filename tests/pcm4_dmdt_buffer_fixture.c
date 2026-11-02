/* Reproduce the inspected dmdt printf + _exit redirection boundary. */
#include <stdio.h>
#include <unistd.h>
int main(int argc,char **argv)
{
    int i;(void)argv;
    if(argc==1)printf("short-query-result\n");
    else for(i=0;i<2000;i++)printf("row %04d\n",i);
    _exit(0);
}
