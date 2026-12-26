#pragma once
#include <StdDEM.h>

#if DEM_CPU_ARCH_X86_COMPATIBLE
#include <immintrin.h>

// Features of the CPU that runs the program, and instructions that not every compiler allows to call in any build

namespace Sys
{

struct CCPUFeatures
{
	bool SSSE3 = false;
	bool PCLMULQDQ = false;
	bool POPCNT = false;
	bool AVX2 = false;            // Supported by both CPU and OS
	bool BMI1 = false;
	bool FastPDEPAndPEXT = false; // AMD CPUs before Zen 3 have these instructions, but shifts are faster there
};

// Detected once, on the first call. Can be used by constructors of global objects.
const CCPUFeatures& GetCPUFeatures();

// The same as in GetCPUFeatures(), but cheap enough to check before each use. False until global objects are constructed.
extern const bool HasFastPDEPAndPEXT;

// GCC and Clang can't inline BMI2 intrinsics into code compiled without BMI2, but assembly is not limited
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__BMI2__)
#define DEM_BMI2_INSTRUCTION(Name, Intrinsic, Type) \
	Type Result; \
	__asm__(Name " %2, %1, %0" : "=r"(Result) : "r"(Value), "r"(Mask)); \
	return Result
#else
#define DEM_BMI2_INSTRUCTION(Name, Intrinsic, Type) return Intrinsic(Value, Mask)
#endif

DEM_FORCE_INLINE U32 PDEP32(U32 Value, U32 Mask) noexcept { DEM_BMI2_INSTRUCTION("pdep", _pdep_u32, U32); }
DEM_FORCE_INLINE U32 PEXT32(U32 Value, U32 Mask) noexcept { DEM_BMI2_INSTRUCTION("pext", _pext_u32, U32); }
#if DEM_CPU_64
DEM_FORCE_INLINE U64 PDEP64(U64 Value, U64 Mask) noexcept { DEM_BMI2_INSTRUCTION("pdep", _pdep_u64, U64); }
DEM_FORCE_INLINE U64 PEXT64(U64 Value, U64 Mask) noexcept { DEM_BMI2_INSTRUCTION("pext", _pext_u64, U64); }
#endif

#undef DEM_BMI2_INSTRUCTION

}

#endif
