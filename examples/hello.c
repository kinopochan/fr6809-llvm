#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* 6809 の 64KB より大きい配列を、ふつうのポインタで */
#define N 200000
static unsigned char sieve[N];
int main(void)
{
    int i, j, n = 0;
    for (i = 2; i < N; i++) {
        if (sieve[i]) continue;
        n++;
        for (j = i * 2; j < N; j += i) sieve[j] = 1;
    }
    printf("Hello from FR6809\n%d primes below %d\n", n, N);
    char *p = malloc(100000); memset(p, 'x', 99999); p[99999] = 0;
    printf("a string of %d characters at %p\n", (int)strlen(p), p);
    double e = 1, t = 1; for (i = 1; i < 20; i++) e += t /= i;
    printf("e = %.6f\n", e);
    return 0;
}
