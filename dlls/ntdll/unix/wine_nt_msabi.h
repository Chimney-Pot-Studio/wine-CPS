/* ntapi_msabi.h - NT API 的 MS x64 ABI 包装层
 *
 * 驱动 (mingw -mms-abi? no, 默认 MS ABI PE) 用 rcx/rdx/r8/r9 传参.
 * 我们的实现是 Linux SysV ABI (rdi/rsi/rdx/rcx...).
 * 这里为每个导出函数生成一个 ms_abi thunk, 把参数搬到 SysV 寄存器再调实现.
 *
 * 局限性: 只支持 <= 4 个整数/指针参数 (我们的 NT API 都满足).
 */
#ifndef NTAPI_MSABI_H
#define NTAPI_MSABI_H

#include <stdint.h>

#define MSABI __attribute__((ms_abi))

/* 每个参数都需要单独的 mov: rcx->rdi, rdx->rsi, r8->rdx, r9->rcx */
#define WRAP0(name, ret) \
    static MSABI ret w_##name(void) { return name(); }
#define WRAP1(name, ret, t1) \
    static MSABI ret w_##name(t1 a1) { return name(a1); }
#define WRAP2(name, ret, t1, t2) \
    static MSABI ret w_##name(t1 a1, t2 a2) { return name(a1, a2); }
#define WRAP3(name, ret, t1, t2, t3) \
    static MSABI ret w_##name(t1 a1, t2 a2, t3 a3) { return name(a1, a2, a3); }
#define WRAP4(name, ret, t1, t2, t3, t4) \
    static MSABI ret w_##name(t1 a1, t2 a2, t3 a3, t4 a4) { return name(a1, a2, a3, a4); }
#define WRAP5(name, ret, t1, t2, t3, t4, t5) \
    static MSABI ret w_##name(t1 a1, t2 a2, t3 a3, t4 a4, t5 a5) { return name(a1, a2, a3, a4, a5); }
#define WRAP6(name, ret, t1, t2, t3, t4, t5, t6) \
    static MSABI ret w_##name(t1 a1, t2 a2, t3 a3, t4 a4, t5 a5, t6 a6) { return name(a1, a2, a3, a4, a5, a6); }
#define WRAP7(name, ret, t1, t2, t3, t4, t5, t6, t7) \
    static MSABI ret w_##name(t1 a1, t2 a2, t3 a3, t4 a4, t5 a5, t6 a6, t7 a7) { return name(a1, a2, a3, a4, a5, a6, a7); }
#define WRAP8(name, ret, t1, t2, t3, t4, t5, t6, t7, t8) \
    static MSABI ret w_##name(t1 a1, t2 a2, t3 a3, t4 a4, t5 a5, t6 a6, t7 a7, t8 a8) { return name(a1, a2, a3, a4, a5, a6, a7, a8); }

#define WRAP9(name, ret, t1,t2,t3,t4,t5,t6,t7,t8,t9) \
    static MSABI ret w_##name(t1 a1,t2 a2,t3 a3,t4 a4,t5 a5,t6 a6,t7 a7,t8 a8,t9 a9) \
    { return name(a1,a2,a3,a4,a5,a6,a7,a8,a9); }
#define WRAP11(name, ret, t1,t2,t3,t4,t5,t6,t7,t8,t9,t10,t11) \
    static MSABI ret w_##name(t1 a1,t2 a2,t3 a3,t4 a4,t5 a5,t6 a6,t7 a7,t8 a8,t9 a9,t10 a10,t11 a11) \
    { return name(a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11); }

#endif
