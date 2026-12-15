const char message[] = "hello";

__attribute__((naked, noreturn, used))
void _start(void)
{
    __asm__(
        "movl $4, %eax\n"
        "movl $1, %ebx\n"
        "movl $message, %ecx\n"
        "movl $5, %edx\n"
        "int $0x80\n"
        "cmpl $5, %eax\n"
        "jne 1f\n"
        "movl $1, %eax\n"
        "movl $7, %ebx\n"
        "int $0x80\n"
        "1:\n"
        "movl $1, %eax\n"
        "movl $8, %ebx\n"
        "int $0x80\n"
        "ud2\n"
    );
}
