#include <stdio.h>
#include "voicefile.h"
int main(int c, char **v)
{
    vf_job j = {0, 0, 0};
    int rc = c > 3 ? (v[1][0] == 'd' ? vf_decode : vf_encode)(v[2], v[3], &j) : 99;
    printf("%d %d %d\n", rc, j.permille, j.ms);
    return 0;
}
