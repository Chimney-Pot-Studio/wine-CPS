import sys

with open('dlls/ntdll/unix/signal_x86_64.c', 'r') as f:
    lines = f.readlines()

# Find the function wine_emulate_cpuid
start = None
for i, line in enumerate(lines):
    if line.strip() == 'static int wine_emulate_cpuid( ucontext_t *ucontext ){':
        start = i
        break

if start is None:
    print("Function not found")
    sys.exit(1)

# Find the end of the function by matching braces
brace_count = 0
end = start
for i in range(start, len(lines)):
    for ch in lines[i]:
        if ch == '{':
            brace_count += 1
        elif ch == '}':
            brace_count -= 1
            if brace_count == 0:
                end = i + 1  # end is exclusive
                break
    if brace_count == 0:
        break

# New wine_emulate_cpuid function
new_func = '''static int wine_emulate_cpuid( ucontext_t *ucontext )
{
    void *rip = (void *)RIP_sig( ucontext );
    struct xcontext context;

    /* Only emulate ud2 that originates from guest code (RIP in user space).
     * Wine's own ntdll is not rewritten, so any ud2 there is a real fault. */
    if (rip < (void *)0x10000) return FALSE;

    /* We hit a breakpoint (debug exception) after the cpuid instruction has executed.
     * The context already contains the real cpuid result. We just need to mask the
     * hypervisor bit and the vendor leaves as required. */
    save_context( &context, ucontext );
    {
        unsigned int a = context.c.Rax & 0xffffffff;
        unsigned int b = context.c.Rbx & 0xffffffff;
        unsigned int c = context.c.Rcx & 0xffffffff;
        unsigned int d = context.c.Rdx & 0xffffffff;

        /* Clear hypervisor bit in leaf 1 and zero the vendor leaves (leaf 0x40000000) */
        if ((context.c.Rax & 0xffffffff) == 1)          /* leaf 1 */
            c &= ~(1u << 31);                           /* clear hypervisor bit */
        if ((context.c.Rax & 0xff000000) == 0x40000000) /* leaf 0x40000000 */
            a = b = c = d = 0;                          /* zero the four registers */

        context.c.Rax = (context.c.Rax & 0xffffffff00000000ULL) | a;
        context.c.Rbx = (context.c.Rbx & 0xffffffff00000000ULL) | b;
        context.c.Rcx = (context.c.Rcx & 0xffffffff00000000ULL) | c;
        context.c.Rdx = (context.c.Rdx & 0xffffffff00000000ULL) | d;
    }
    restore_context( &context, ucontext );
    /* Note: The breakpoint is triggered after the cpuid instruction, so RIP is already
     * pointing to the next instruction. We do not adjust RIP. */
    return TRUE;
}'''

# Build new lines: lines before start, then new_func, then lines after end
new_lines = lines[:start]
new_lines.append(new_func)
new_lines.append('\n')  # blank line after function
new_lines.extend(lines[end:])

with open('dlls/ntdll/unix/signal_x86_64.c', 'w') as f:
    f.writelines(new_lines)