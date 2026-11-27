
#include "functions.h"

static int is_prime(int n) {
    if (n < 2)
        return 0;

    for (int i = 2; i < n; i++) {
        if (n % i == 0)
            return 0;
    }

    return 1;
}

int prime_count(int a, int b) {
    if (a < 1 || b < a)
        return -1;

    int count = 0;

    for (int i = a; ; i++) {
        if (is_prime(i))
            count++;

        if (i == b)
            break;
    }

    return count;
}

int gcd(int a, int b) {
    if (a < 1 || b < 1)
        return -1;

    while (b != 0) {
        int temp = b;
        b = a % b;
        a = temp;
    }

    return a;
}
