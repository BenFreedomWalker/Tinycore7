#include <stdint.h>

static const char message[] = "hello";

__attribute__((naked, noreturn, used))
void _start(void)
{
    __asm__(
        "movl $4, %eax\n"
        "movl $1, %ebx\n"
        "movl $message, %ecx\n"
        "movl $5, %edx\n"
        "int $0x80\n"
        "movl $1, %eax\n"
        "movl $7, %ebx\n"
        "int $0x80\n"
        "ud2\n"
    );
}
