#include <stdio.h>
#include <unistd.h>
int main(void) {
    for (int i = 0; i < 5; i++) {
        printf("Hello from a QNX container! tick=%d\n", i);
        fflush(stdout);
        sleep(1);
    }
    return 0;
}
