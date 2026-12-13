#pragma once

#include <mlibc/sysdep-signatures.hpp>

namespace mlibc {

struct DemoSysdepTags :
	LibcPanic,
	LibcLog,
	Isatty,
	Write,
	TpSet,
	AnonAllocate,
	AnonFree,
	Seek,
	Exit,
	Close,
	FutexWake,
	FutexWait,
	Read,
	Open,
	VmMap,
	VmUnmap,
	ClockGet
{};

template<typename Tag>
using Sysdeps = SysdepOf<DemoSysdepTags, Tag>;

struct SysdepTraits {
	static constexpr bool usesRtNetlink = false;
	static constexpr bool cloneClearsTid = false;
};

} // namespace mlibc
