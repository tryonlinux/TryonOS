/* Hello, in C. Run it with:  tcc hello.c
   or give it your name:      tcc hello.c Sam
   Change it in texty (texty hello.c), then run it again. */
#include <stdio.h>

int main(int argc, char **argv) {
    const char *name = argc > 1 ? argv[1] : "world";
    printf("Hello, %s!\n", name);
    for (int i = 1; i <= 5; i++)
        printf("%d squared is %d\n", i, i * i);
    return 0;
}
