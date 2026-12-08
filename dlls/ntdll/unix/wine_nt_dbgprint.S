/* dbgprint_thunk.S - DbgPrint MS->SysV ABI thunk
 *
 * 驱动 (MS x64) : rcx=fmt, rdx=a1, r8=a2, r9=a3 (+ shadow space)
 * 我们的 SysV   : rdi=fmt, rsi=a1, rdx=a2, rcx=a3
 */
.intel_syntax noprefix
.text
.globl __msabi_DbgPrint_thunk
.type  __msabi_DbgPrint_thunk, @function
__msabi_DbgPrint_thunk:
    mov     rdi, rcx          /* fmt */
    mov     rsi, rdx          /* arg1 */
    mov     rdx, r8           /* arg2 */
    mov     rcx, r9           /* arg3 */
    mov     rax, rsp          /* varargs: SysV 要求 al = vector register count */
    mov     r10, 0
    mov     al, r10b          /* al = 0 (无 float 参数) */
    jmp     wnti_DbgPrint          /* tail-call SysV 实现 */
.size __msabi_DbgPrint_thunk, .-__msabi_DbgPrint_thunk
.section .note.GNU-stack,"",@progbits
