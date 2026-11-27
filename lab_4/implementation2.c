
#include "functions.h"
#include <stdlib.h>

int prime_count(int a, int b) {
    if (a < 1 || b < a)
        return -1;

    size_t size = (size_t)b + 1;

    char *sieve = calloc(size, sizeof(char));

    if (sieve == NULL)
        return -1;

    for (size_t i = 2; i <= (size_t)b; i++)
        sieve[i] = 1;

    for (size_t i = 2; i <= (size_t)b / i; i++) {
        if (sieve[i]) {
            for (size_t j = i * i; j <= (size_t)b; j += i)
                sieve[j] = 0;
        }
    }
    int count = 0;

    for (size_t i = (size_t)a; ; i++) {
        if (sieve[i])
            count++;

        if (i == (size_t)b)
            break;
    }

    free(sieve);

    return count;
}

int gcd(int a, int b) {
    if (a < 1 || b < 1)
        return -1;

    int min = (a < b) ? a : b;

    for (int i = min; i >= 1; i--) {
        if (a % i == 0 && b % i == 0)
            return i;
    }

    return 1;
}