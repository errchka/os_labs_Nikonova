
#include <stdio.h>
#include <stdlib.h>
#include <dlfcn.h>

typedef int (*PrimeCountFunc)(int, int);
typedef int (*GcdFunc)(int, int);

void *load_library(
    const char *path,
    PrimeCountFunc *prime,
    GcdFunc *gcd_func
) {
    void *handle = dlopen(path, RTLD_LAZY);

    if (handle == NULL) {
        printf("Library loading error: %s\n", dlerror());
        return NULL;
    }

    dlerror();

    *prime = (PrimeCountFunc)dlsym(handle, "prime_count");

    const char *error = dlerror();

    if (error != NULL) {
        printf("Function loading error: %s\n", error);
        dlclose(handle);
        return NULL;
    }

    *gcd_func = (GcdFunc)dlsym(handle, "gcd");

    error = dlerror();

    if (error != NULL) {
        printf("Function loading error: %s\n", error);
        dlclose(handle);
        return NULL;
    }

    return handle;
}

int main(void) {
    void *handle = NULL;

    PrimeCountFunc prime = NULL;
    GcdFunc gcd_func = NULL;

    int current = 1;

    handle = load_library(
        "./libimplementation1.so",
        &prime,
        &gcd_func
    );

    if (handle == NULL)
        return 1;

    printf("Program 2: dynamic loading\n");
    printf("Current library: implementation 1\n");
    printf("Commands:\n");
    printf("0 - switch library\n");
    printf("1 a b - count prime numbers\n");
    printf("2 a b - find GCD\n");

    char line[256];

    while (1) {
        int command, a, b;

        printf("\nEnter command: ");

        if (fgets(line, sizeof(line), stdin) == NULL)
            break;

        if (sscanf(line, "%d", &command) != 1) {
            printf("Invalid input.\n");
            continue;
        }

        if (command == 0) {
            int next = (current == 1) ? 2 : 1;

            const char *path = (next == 1)
                ? "./libimplementation1.so"
                : "./libimplementation2.so";

            PrimeCountFunc new_prime;
            GcdFunc new_gcd;

            void *new_handle = load_library(
                path,
                &new_prime,
                &new_gcd
            );

            if (new_handle != NULL) {
                dlclose(handle);

                handle = new_handle;
                prime = new_prime;
                gcd_func = new_gcd;
                current = next;

                printf("Switched to implementation %d\n", current);
            }

            continue;
        }

        if (sscanf(line, "%d %d %d", &command, &a, &b) != 3) {
            printf("Invalid input. Enter command and two arguments.\n");
            continue;
        }

        if (command == 1) {
            int result = prime(a, b);

            if (result == -1)
                printf("Invalid arguments or memory allocation error.\n");
            else
                printf("Prime numbers count: %d\n", result);
        }
        else if (command == 2) {
            int result = gcd_func(a, b);

            if (result == -1)
                printf("Invalid arguments.\n");
            else
                printf("GCD: %d\n", result);
        }
        else {
            printf("Unknown command.\n");
        }
    }

    dlclose(handle);

    return 0;
}
