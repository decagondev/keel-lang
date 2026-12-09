/* For fake_cc.sh: a program that prints its arguments, one per line. */
#include <stdio.h>

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        printf("%s\n", argv[i]);
    }
    return 3;
}
