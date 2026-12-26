#include "CPU.h"

#if DEM_CPU_ARCH_X86_COMPATIBLE
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif

namespace Sys
{

static void CPUID(int Leaf, int (&Regs)[4])
{
#if defined(_MSC_VER)
	__cpuidex(Regs, Leaf, 0);
#else
	__cpuid_count(Leaf, 0, Regs[0], Regs[1], Regs[2], Regs[3]);
#endif
}
//---------------------------------------------------------------------

static U32 GetRegistersSavedByOS()
{
#if defined(_MSC_VER) && !defined(__clang__)
	return static_cast<U32>(_xgetbv(0));
#else
	U32 Low, High;
	__asm__("xgetbv" : "=a"(Low), "=d"(High) : "c"(0));
	return Low;
#endif
}
//---------------------------------------------------------------------

static bool HasBit(int Reg, int Bit) { return (Reg >> Bit) & 1; }
//---------------------------------------------------------------------

static CCPUFeatures DetectCPUFeatures()
{
	CCPUFeatures Features;

	int Regs[4]; // EAX, EBX, ECX, EDX
	CPUID(0, Regs);
	const int LastLeaf = Regs[0];
	const bool IsAMD = (Regs[1] == 0x68747541 || Regs[1] == 0x6f677948); // "Auth"enticAMD or "Hygo"nGenuine, a Zen 1 clone

	CPUID(1, Regs);
	const int Family = ((Regs[0] >> 8) & 0xf) + ((Regs[0] >> 20) & 0xff);
	Features.SSSE3 = HasBit(Regs[2], 9);
	Features.PCLMULQDQ = HasBit(Regs[2], 1);
	Features.POPCNT = HasBit(Regs[2], 23);
	const bool OSSavesAVX = HasBit(Regs[2], 27) && (GetRegistersSavedByOS() & 6) == 6;

	if (LastLeaf >= 7)
	{
		CPUID(7, Regs);
		Features.AVX2 = OSSavesAVX && HasBit(Regs[1], 5);
		Features.BMI1 = HasBit(Regs[1], 3);
		Features.FastPDEPAndPEXT = HasBit(Regs[1], 8) && !(IsAMD && Family < 0x19); // Family 0x19 is Zen 3
	}

	return Features;
}
//---------------------------------------------------------------------

const CCPUFeatures& GetCPUFeatures()
{
	static const CCPUFeatures Features = DetectCPUFeatures();
	return Features;
}
//---------------------------------------------------------------------

const bool HasFastPDEPAndPEXT = GetCPUFeatures().FastPDEPAndPEXT;

}

#endif
