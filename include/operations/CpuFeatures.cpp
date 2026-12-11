#include "operations/CpuFeatures.h"

#if defined(_MSC_VER)
#include <intrin.h>

bool cpuSupportsAVX() {
    int info[4];
    __cpuid(info, 1);
    const bool osxsave = (info[2] & (1 << 27)) != 0; // SO usa XSAVE/XRSTOR
    const bool avx = (info[2] & (1 << 28)) != 0;     // CPU tem AVX
    if (!osxsave || !avx) return false;
    // o SO precisa salvar os registradores XMM (bit 1) e YMM (bit 2) na troca de contexto
    const unsigned long long xcr0 = _xgetbv(0);
    return (xcr0 & 0x6) == 0x6;
}
#else
bool cpuSupportsAVX() {
    return __builtin_cpu_supports("avx");
}
#endif
