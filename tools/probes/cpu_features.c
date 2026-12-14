/* Print the SIMD features the VM exposes to QNX (decides which inference kernels can run). */
#include <stdio.h>

int main(void)
{
    __builtin_cpu_init();
    printf("sse4.2=%d avx=%d avx2=%d fma=%d avx512f=%d f16c=%d\n",
           __builtin_cpu_supports("sse4.2"), __builtin_cpu_supports("avx"), __builtin_cpu_supports("avx2"),
           __builtin_cpu_supports("fma"), __builtin_cpu_supports("avx512f"), __builtin_cpu_supports("f16c"));
    return 0;
}
