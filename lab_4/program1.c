
#include <stdio.h>
#include "functions.h"

int main(void) {
    int command, a, b;
    char line[256];

    printf("Program 1: static linking\n");
    printf("Available commands:\n");
    printf("1 a b - count prime numbers\n");
    printf("2 a b - find GCD\n");
    printf("0 - not available in this program\n");

    while (1) {
        printf("\nEnter command: ");

        if (fgets(line, sizeof(line), stdin) == NULL)
            break;

        if (sscanf(line, "%d %d %d", &command, &a, &b) != 3) {
            if (sscanf(line, "%d", &command) == 1 && command == 0) {
                printf("Switching is available only in program 2.\n");
            } else {
                printf("Invalid input.\n");
            }
            continue;
        }

        if (command == 1) {
            int result = prime_count(a, b);

            if (result == -1)
                printf("Invalid arguments.\n");
            else
                printf("Prime numbers count: %d\n", result);
        }
        else if (command == 2) {
            int result = gcd(a, b);

            if (result == -1)
                printf("Invalid arguments.\n");
            else
                printf("GCD: %d\n", result);
        }
        else {
            printf("Unknown command.\n");
        }
    }

    return 0;
}
