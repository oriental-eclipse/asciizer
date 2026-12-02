#include <stdio.h>

int main(void){
    #if defined(_WIN32)
        printf("asciizer build check: Windows target OK\n");
    #elif defined(__linux__)
        printf("asciizer build check: Linux target OK\n");
    #else   
        printf("asciizer build check: Other target OK");
    #endif
    
    return 0;
}
