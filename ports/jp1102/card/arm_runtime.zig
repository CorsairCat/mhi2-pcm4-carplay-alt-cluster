// Intentionally empty. Let -fcompiler-rt supply the toolchain's compiler_rt.o.
// Compiling compiler_rt.zig here as a second, ordinary translation unit
// lowered __aeabi_memcpy to itself on arm-freestanding-eabi.
