
#include <elf.h>
#include <link.h>

#include <frg/manual_box.hpp>
#include <frg/mutex.hpp>
#include <frg/small_vector.hpp>
#include <frg/optional.hpp>
#include <frg/string.hpp>

#include <abi-bits/auxv.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/dlapi.hpp>
#include <mlibc/rtld-config.hpp>
#include <mlibc/rtld-abi.hpp>
#include <mlibc/stack_protector.hpp>
#include <mlibc/page_size.hpp>
#include <internal-config.h>
#include <abi-bits/auxv.h>

#include "elf.hpp"
#include "linker.hpp"

#if __MLIBC_POSIX_OPTION
#include <dlfcn.h>
#endif

#define HIDDEN  __attribute__((__visibility__("hidden")))
#define EXPORT  __attribute__((__visibility__("default")))

#ifndef MLIBC_STATIC_BUILD
extern HIDDEN void *_GLOBAL_OFFSET_TABLE_[];
extern HIDDEN elf_dyn _DYNAMIC[];
#endif

namespace mlibc {
	// Declared in options/internal/mlibc/tcb.hpp.
	bool tcb_available_flag = false;
} // namespace mlibc

mlibc::RtldConfig rtldConfig = {
	// set automatically when AT_SECURE is passed by the kernel
	// disables LD_LIBRARY_PATH and LD_PRELOAD
	.secureRequired = false,
	// set to enable rtld logging, also can be enabled by environment variables:
	.debug = false, // MLIBC_RTLD_DEBUG=1
	.debugVerbose = false // MLIBC_RTLD_DEBUG_VERBOSE=1
};

uintptr_t *entryStack;
static constinit Tcb earlyTcb{};
frg::manual_box<ObjectRepository> initialRepository;
frg::manual_box<Scope> globalScope;

frg::manual_box<RuntimeTlsMap> runtimeTlsMap;
frg::manual_box<FutexLock> runtimeTlsMapLock;
// Serializes all access to the repository, scopes, and object lifecycle state.
constinit RecursiveFutexLock loaderLock;

struct DlError {
	frg::string<LdsoAllocator> message;
	frg::string<LdsoAllocator> pendingMessage;
	bool pending;
};

using DlErrorMap = frg::hash_map<Tcb *, DlError, frg::hash<Tcb *>, LdsoAllocator>;
frg::manual_box<DlErrorMap> dlErrors;

// We use a small vector to avoid memory allocation for the default library paths
frg::manual_box<frg::small_vector<frg::string_view, MLIBC_NUM_DEFAULT_LIBRARY_PATHS, LdsoAllocator>> libraryPaths;
// The default library paths come last in libraryPaths.
size_t numDefaultLibraryPaths = 0;

frg::manual_box<frg::vector<frg::string_view, LdsoAllocator>> preloads;

static SharedObject *executableSO;
static uintptr_t vdsoBase = 0;
extern HIDDEN char __ehdr_start[];

// Global debug interface variable
DebugInterface globalDebugInterface;

extern "C" [[gnu::weak, gnu::visibility("hidden")]]
void __mlibc_sysdep_rtld_postfork() { }

#ifndef MLIBC_STATIC_BUILD

#ifdef __m68k__
#define PCREL_ADDR(SYMBOL, OUT_VAR) \
	asm volatile( \
		"lea (" #SYMBOL ",%%pc), %0" \
		: "=a" (OUT_VAR) \
	)
#elif defined(__mips64)
#define PCREL_ADDR(SYMBOL, OUT_VAR) \
    asm volatile( \
        "lui %0, %%hi(%%neg(%%gp_rel(" #SYMBOL ")))\n\t" \
        "daddiu %0, %0, %%lo(%%neg(%%gp_rel(" #SYMBOL ")))\n\t" \
        "dsubu %0, $gp, %0" \
        : "=r"(OUT_VAR) \
    );
#endif

// Use a PC-relative instruction sequence to find our runtime load address.
[[gnu::always_inline]]
inline uintptr_t getLdsoBase() {
#if defined(__x86_64__) || defined(__i386__) || defined(__aarch64__) || defined(__loongarch64)
	// On x86_64, the first GOT entry holds the link-time address of _DYNAMIC.
	// TODO: This isn't guaranteed on AArch64, so this might fail with some linkers.
	auto linktime_dynamic = reinterpret_cast<uintptr_t>(_GLOBAL_OFFSET_TABLE_[0]);
	auto runtime_dynamic = reinterpret_cast<uintptr_t>(_DYNAMIC);
	return runtime_dynamic - linktime_dynamic;
#elif defined(__riscv)
	return reinterpret_cast<uintptr_t>(&__ehdr_start);
#elif defined(__m68k__)
	uintptr_t *gotpc;
	uintptr_t dynamic;
	PCREL_ADDR(_GLOBAL_OFFSET_TABLE_@GOTPC, gotpc);
	PCREL_ADDR(_DYNAMIC, dynamic);
	auto linktime_dynamic = gotpc[0];
	return dynamic - linktime_dynamic;
#elif defined(__mips__)
    uintptr_t base;
	PCREL_ADDR(__ehdr_start, base);
    return base; 
#else
	#error Unknown architecture!
#endif
}

[[gnu::always_inline]]
inline elf_dyn *getPcDynamic() {
#if defined(__m68k__) || defined(__mips__)
	elf_dyn *dynamic;
	PCREL_ADDR(_DYNAMIC, dynamic);
	return dynamic;
#else
	return _DYNAMIC;
#endif
}

// Relocates the dynamic linker (i.e. this DSO) itself.
// Assumptions:
// - There are no references to external symbols.
// Note that this code is fragile in the sense that it must not contain relocations itself.
// TODO: Use tooling to verify this at compile time.
extern "C"
#if (defined(__m68k__) || defined(__mips64)) \
	&& (defined(__GNUC__) && !defined(__clang__))
// GCC creates a jump table here, which it gets with GOT on m68k...
[[gnu::optimize("no-jump-tables")]]
#endif
void relocateSelf() {
	auto dynamic = getPcDynamic();
	
	size_t rela_offset = 0;
	size_t rela_size = 0;
	size_t rel_offset = 0;
	size_t rel_size = 0;
	size_t relr_offset = 0;
	size_t relr_size = 0;
	size_t got_offset = 0;
	size_t local_gotno = 0;
	for(size_t i = 0; dynamic[i].d_tag != DT_NULL; i++) {
		auto ent = &dynamic[i];
		switch(ent->d_tag) {
		case DT_REL: rel_offset = ent->d_un.d_ptr; break;
		case DT_RELSZ: rel_size = ent->d_un.d_val; break;
		case DT_RELA: rela_offset = ent->d_un.d_ptr; break;
		case DT_RELASZ: rela_size = ent->d_un.d_val; break;
		case DT_RELR: relr_offset = ent->d_un.d_ptr; break;
		case DT_RELRSZ: relr_size = ent->d_un.d_val; break;
		case DT_PLTGOT: got_offset = ent->d_un.d_ptr; break;
		case DT_MIPS_LOCAL_GOTNO: local_gotno = ent->d_un.d_val; break;
		}
	}

	auto ldso_base = getLdsoBase();

	for (size_t i = 0; i < local_gotno; i++) {
		auto p = reinterpret_cast<uintptr_t *>(ldso_base + got_offset + i * sizeof(uintptr_t));
		*p += ldso_base;
	}


	for(size_t disp = 0; disp < rela_size; disp += sizeof(elf_rela)) {
		auto reloc = reinterpret_cast<elf_rela *>(ldso_base + rela_offset + disp);

		auto type = ELF_R_TYPE(reloc->r_info);
		if(ELF_R_SYM(reloc->r_info))
			__builtin_trap();

		auto p = reinterpret_cast<void *>(ldso_base + reloc->r_offset);
		switch(type) {
		case R_NONE:
			break;
		#ifdef R_RELATIVE
		case R_RELATIVE:
			storeUnaligned<uintptr_t>(p, ldso_base + reloc->r_addend);
			break;
		#endif
		default:
			__builtin_trap();
		}
	}

	for(size_t disp = 0; disp < rel_size; disp += sizeof(elf_rel)) {
		auto reloc = reinterpret_cast<elf_rel *>(ldso_base + rel_offset + disp);

		auto type = ELF_R_TYPE(reloc->r_info);
		if(ELF_R_SYM(reloc->r_info))
			__builtin_trap();

		auto p = reinterpret_cast<void *>(ldso_base + reloc->r_offset);
		switch(type) {
		case R_NONE:
			break;
		#ifdef __mips64
		case (R_MIPS_64 << 8) | R_MIPS_REL32: {
			uintptr_t value = loadUnaligned<uintptr_t>(p);
			value += ldso_base;
			storeUnaligned(p, value);
		} break;
		#endif
		#ifdef R_RELATIVE
		case R_RELATIVE: {
			uintptr_t value = loadUnaligned<uintptr_t>(p);
			value += ldso_base;
			storeUnaligned(p, value);
		} break;
		#endif
		default:
			__builtin_trap();
		}
	}

	char *addr = nullptr;
	for(size_t disp = 0; disp < relr_size; disp += sizeof(elf_relr)) {
		auto entry = *(elf_relr *)(ldso_base + relr_offset + disp);

		// Even entry indicates the beginning address.
		if(!(entry & 1)) {
			addr = (char *)(ldso_base + entry);
			__ensure(addr);

			elf_addr reloc = loadUnaligned<elf_addr>(addr);
			reloc += ldso_base;
			storeUnaligned(addr, reloc);
			addr += sizeof(elf_addr);
		}else {
			// Odd entry indicates entry is a bitmap of the subsequent locations to be relocated.

			// The first bit of an entry is always a marker about whether the entry is an address or a bitmap,
			// discard it.
			entry >>= 1;

			for(int i = 0; entry; ++i) {
				if(entry & 1) {
					auto ptr = addr + i * sizeof(elf_addr);
					elf_addr reloc = loadUnaligned<elf_addr>(ptr);
					reloc += ldso_base;
					storeUnaligned(ptr, reloc);
				}
				entry >>= 1;
			}

			// Each entry describes at max 63 (on 64bit) or 31 (on 32bit) subsequent locations.
			addr += (CHAR_BIT * sizeof(elf_relr) - 1) * sizeof(elf_addr);
		}
	}
}
#endif

extern "C" [[ gnu::visibility("default") ]] void *__rtld_allocateTcb() {
	frg::unique_lock lock{loaderLock};
	auto tcb = allocateTcb();
	initTlsObjects(tcb, globalScope->_objects, false);
	return tcb;
}

extern "C" {
	[[ gnu::visibility("hidden") ]] void dl_debug_state() {
		// This function is used to signal changes in the debugging link map,
		// GDB just sets a breakpoint on this function and we can call it
		// everytime we update the link map. We don't need to implement
		// anything besides defining and calling it.
	}
}

extern "C" [[gnu::alias("dl_debug_state"), gnu::visibility("default")]] void _dl_debug_state() noexcept;

// This symbol can be used by GDB to find the global interface structure
[[ gnu::visibility("default") ]] DebugInterface *_dl_debug_addr = &globalDebugInterface;

namespace {

frg::vector<frg::string_view, LdsoAllocator> parseList(frg::string_view paths, frg::string_view separators) {
	frg::vector<frg::string_view, LdsoAllocator> list{getLdsoAllocator()};

	size_t p = 0;
	while(p < paths.size()) {
		size_t s; // Offset of next colon or end of string.
		if(size_t cs = paths.find_first_of(separators, p); cs != size_t(-1)) {
			s = cs;
		}else{
			s = paths.size();
		}

		auto path = paths.sub_string(p, s - p);
		p = s + 1;

		if(path.size() == 0)
			continue;

		if(path.ends_with("/")) {
			size_t i = path.size() - 1;
			while(i > 0 && path[i] == '/')
				i--;
			path = path.sub_string(0, i + 1);
		}

		if(path == "/")
			path = "";

		list.push_back(path);
	}

	return list;
}

void setupVdso(uintptr_t vdsoBase) {
	auto vdso_header = reinterpret_cast<elf_ehdr *>(vdsoBase);
	auto vdso_phdrs = reinterpret_cast<void *>(vdsoBase + vdso_header->e_phoff);
	elf_dyn *vdso_dynamic = nullptr;
	uint32_t vdso_dynamic_flags = 0;
	uintptr_t actual_base = 0;
	bool found_load = false;

	for (size_t i = 0; i < vdso_header->e_phnum; i++) {
		auto phdr = reinterpret_cast<elf_phdr *>(
		    vdsoBase + vdso_header->e_phoff + i * vdso_header->e_phentsize
		);
		if (phdr->p_type == PT_LOAD) {
			actual_base = vdsoBase - phdr->p_vaddr + phdr->p_offset;
			found_load = true;
		}

		if (phdr->p_type == PT_DYNAMIC) {
			vdso_dynamic = reinterpret_cast<elf_dyn *>(vdsoBase + phdr->p_offset);
			vdso_dynamic_flags = phdr->p_flags;
		}
	}

	if (!found_load || !vdso_dynamic)
		return;

	const char *vdso_strtab = nullptr;
	size_t vdso_soname_offset = 0;

	for (auto dyn = vdso_dynamic; dyn->d_tag != DT_NULL; dyn++) {
		switch (dyn->d_tag) {
		case DT_STRTAB:
			vdso_strtab = reinterpret_cast<const char *>(actual_base + dyn->d_un.d_ptr);
			break;
		case DT_SONAME:
			vdso_soname_offset = dyn->d_un.d_val;
			break;
		}
	}

	if (!vdso_strtab)
		return;

	auto vdso_soname = &vdso_strtab[vdso_soname_offset];

	if (rtldConfig.debug) {
		mlibc::infoLogger() << "rtld: vDSO base:   " << (void*)vdsoBase << frg::endlog;
		mlibc::infoLogger() << "rtld: vDSO actual: " << (void*)actual_base << frg::endlog;
		mlibc::infoLogger() << "rtld: vDSO name:   " << vdso_soname << frg::endlog;
	}

	auto vdso = initialRepository->injectObjectFromDts(vdso_soname,
		frg::string<LdsoAllocator> { getLdsoAllocator() }, actual_base, vdso_dynamic, vdso_dynamic_flags, 1);
	vdso->phdrPointer = vdso_phdrs;
	vdso->phdrCount = vdso_header->e_phnum;
	vdso->phdrEntrySize = vdso_header->e_phentsize;
}

} // namespace

#ifndef MLIBC_STATIC_BUILD
static constexpr uint64_t supportedDtFlags = DF_BIND_NOW;
static constexpr uint64_t supportedDtFlags1 = DF_1_NOW;
#endif

extern "C" void *interpreterMain(uintptr_t *entry_stack) {
	if(rtldConfig.debug)
		mlibc::infoLogger() << "Entering ld.so" << frg::endlog;
	entryStack = entry_stack;

	// Set up an early TCB such that we can cache our own TID.
	// The TID is needed to use futexes, so this caching saves a lot of syscalls.
	earlyTcb.selfPointer = &earlyTcb;
	earlyTcb.tid = mlibc::this_tid();
	if(mlibc::sysdep<TpSet>(mlibc::tcb_to_tp(&earlyTcb)))
		__ensure(!"sys_tp_set() failed");
	mlibc::tcb_available_flag = true;

	runtimeTlsMapLock.initialize();
	runtimeTlsMap.initialize();
	libraryPaths.initialize(getLdsoAllocator());
	preloads.initialize(getLdsoAllocator());
	dlErrors.initialize(frg::hash<Tcb *>{}, getLdsoAllocator());

	void *phdr_pointer = nullptr;
	size_t phdr_entry_size = 0;
	size_t phdr_count = 0;
	void *entry_pointer = nullptr;
	void *stack_entropy = nullptr;

	const char *execfn = "(executable)";

#ifndef MLIBC_STATIC_BUILD
	using ctor_fn = void(*)(void);

	ctor_fn *ldso_ctors = nullptr;
	size_t num_ldso_ctors = 0;

	auto ldso_base = getLdsoBase();
	if(rtldConfig.debug) {
		mlibc::infoLogger() << "ldso: Own base address is: 0x"
				<< frg::hex_fmt(ldso_base) << frg::endlog;
		mlibc::infoLogger() << "ldso: Own dynamic section is at: " << _DYNAMIC << frg::endlog;
	}

#ifdef __x86_64__
	// These entries are reserved on x86_64.
	// TODO: Use a fake PLT stub that reports an error message?
	_GLOBAL_OFFSET_TABLE_[1] = nullptr;
	_GLOBAL_OFFSET_TABLE_[2] = nullptr;
#endif

	// Validate our own dynamic section.
	// Here, we make sure that the dynamic linker does not need relocations itself.
	uintptr_t strtab_offset = 0;
	uintptr_t soname_str = 0;
	for(size_t i = 0; _DYNAMIC[i].d_tag != DT_NULL; i++) {
		auto ent = &_DYNAMIC[i];
		switch(ent->d_tag) {
		case DT_STRTAB: strtab_offset = ent->d_un.d_ptr; break;
		case DT_SONAME: soname_str = ent->d_un.d_val; break;
		case DT_INIT_ARRAY: ldso_ctors = reinterpret_cast<ctor_fn *>(ent->d_un.d_ptr + ldso_base); break;
		case DT_INIT_ARRAYSZ: num_ldso_ctors = ent->d_un.d_val / sizeof(ctor_fn); break;
		case DT_HASH:
		case DT_GNU_HASH:
		case DT_STRSZ:
		case DT_SYMTAB:
		case DT_SYMENT:
		case DT_RELA:
		case DT_RELASZ:
		case DT_RELAENT:
		case DT_RELACOUNT:
		case DT_DEBUG:
		case DT_REL:
		case DT_RELSZ:
		case DT_RELENT:
		case DT_RELCOUNT:
		case DT_RELR:
		case DT_RELRSZ:
		case DT_RELRENT:
		case DT_PLTGOT:
		case DT_BIND_NOW:
			continue;
		#ifdef __mips__
		case DT_MIPS_LOCAL_GOTNO:
		case DT_MIPS_SYMTABNO:
		case DT_MIPS_GOTSYM:
		case DT_MIPS_UNREFEXTNO:
		case DT_MIPS_BASE_ADDRESS:
		case DT_MIPS_XHASH:
			continue;
		case DT_MIPS_RLD_VERSION:
			if(ent->d_un.d_val != 1) {
				mlibc::panicLogger() << "rtld: unexpected DT_MIPS_RLD_VERSION value of " << frg::hex_fmt(ent->d_un.d_val) << " in program interpreter" << frg::endlog;
			}
			continue;
		case DT_MIPS_FLAGS:
			if(ent->d_un.d_val & ~(1 << 1)) {
				mlibc::panicLogger() << "rtld: unexpected DT_MIPS_FLAGS value of " << frg::hex_fmt(ent->d_un.d_val) << " in program interpreter" << frg::endlog;
			}
			continue;
		#endif
		case DT_FLAGS: {
			if((ent->d_un.d_val & ~supportedDtFlags) == 0) {
				continue;
			}
			mlibc::panicLogger() << "rtld: unexpected DT_FLAGS value of " << frg::hex_fmt(ent->d_un.d_val) << " in program interpreter" << frg::endlog;
			break;
		}
		case DT_FLAGS_1: {
			if((ent->d_un.d_val & ~supportedDtFlags1) == 0) {
				continue;
			}
			mlibc::panicLogger() << "rtld: unexpected DT_FLAGS_1 value of " << frg::hex_fmt(ent->d_un.d_val) << " in program interpreter" << frg::endlog;
			break;
		}
		default:
			mlibc::panicLogger() << "rtld: unexpected dynamic entry " << ent->d_tag << " in program interpreter" << frg::endlog;
		}
	}
	__ensure(strtab_offset);
	__ensure(soname_str);

#endif // !defined(MLIBC_STATIC_BUILD)

	// Find the auxiliary vector by skipping args and environment.
	auto aux = entryStack;
	aux += *aux + 1; // First, we skip argc and all args.
	__ensure(!*aux);
	aux++;

	const char *env_ld_library_path = nullptr;
	const char *env_ld_preload = nullptr;

	auto match_config = [](frg::string_view v) {
		const frg::tuple<const frg::string_view, bool &> config_mapping[] = {
			{"MLIBC_RTLD_DEBUG", rtldConfig.debug},
			{"MLIBC_RTLD_DEBUG_VERBOSE", rtldConfig.debug},
			{"MLIBC_RTLD_DEBUG_VERBOSE", rtldConfig.debugVerbose}
		};

		for (auto [env, config] : config_mapping) {
			if (v == env)
				config = true;
		}
	};

	while(*aux) { // Loop through the environment.
		auto env = reinterpret_cast<char *>(*aux);
		frg::string_view view{env};
		size_t s = view.find_first('=');

		if(s == size_t(-1))
			mlibc::panicLogger() << "rtld: environment '" << env << "' is missing a '='" << frg::endlog;

		auto name = view.sub_string(0, s);
		auto value = const_cast<char *>(view.data() + s + 1);

		if(name == "LD_LIBRARY_PATH" && *value) {
			env_ld_library_path = value;
		}else if(name == "LD_PRELOAD" && *value) {
			env_ld_preload = value;
		}else if (*value && *value != '\0'){
			match_config(name);
		}

		aux++;
	}
	aux++;

	// Parse the actual vector.
	while(true) {
		auto value = aux + 1;
		if(!(*aux))
			break;

		if(rtldConfig.debug) {
			switch(*aux) {
				case AT_PHDR: mlibc::infoLogger() << "AT_PHDR: 0x" << frg::hex_fmt{*value} << frg::endlog; break;
				case AT_PHENT: mlibc::infoLogger() << "AT_PHENT: " << *value << frg::endlog; break;
				case AT_PHNUM: mlibc::infoLogger() << "AT_PHNUM: " << *value << frg::endlog; break;
				case AT_ENTRY: mlibc::infoLogger() << "AT_ENTRY: 0x" << frg::hex_fmt{*value} << frg::endlog; break;
				case AT_PAGESZ: mlibc::infoLogger() << "AT_PAGESZ: " << *value << frg::endlog; break;
				case AT_BASE: mlibc::infoLogger() << "AT_BASE: 0x" << frg::hex_fmt{*value} << frg::endlog; break;
				case AT_FLAGS: mlibc::infoLogger() << "AT_FLAGS: 0x" << frg::hex_fmt{*value} << frg::endlog; break;
				case AT_NOTELF: mlibc::infoLogger() << "AT_NOTELF: " << frg::hex_fmt{*value} << frg::endlog; break;
				case AT_UID: mlibc::infoLogger() << "AT_UID: " << *value << frg::endlog; break;
				case AT_EUID: mlibc::infoLogger() << "AT_EUID: " << *value << frg::endlog; break;
				case AT_GID: mlibc::infoLogger() << "AT_GID: " << *value << frg::endlog; break;
				case AT_EGID: mlibc::infoLogger() << "AT_EGID: " << *value << frg::endlog; break;
#ifdef AT_PLATFORM
 				case AT_PLATFORM: mlibc::infoLogger() << "AT_PLATFORM: " << reinterpret_cast<const char *>(*value) << frg::endlog; break;
#endif
#ifdef AT_HWCAP
				case AT_HWCAP: mlibc::infoLogger() << "AT_HWCAP: " << frg::hex_fmt{*value} << frg::endlog; break;
#endif
#ifdef AT_CLKTCK
				case AT_CLKTCK: mlibc::infoLogger() << "AT_CLKTCK: " << *value << frg::endlog; break;
#endif
#ifdef AT_FPUCW
				case AT_FPUCW: mlibc::infoLogger() << "AT_FPUCW: " << frg::hex_fmt{*value} << frg::endlog; break;
#endif
#ifdef AT_SECURE
 				case AT_SECURE: mlibc::infoLogger() << "AT_SECURE: " << *value << frg::endlog; break;
#endif
#ifdef AT_RANDOM
 				case AT_RANDOM: mlibc::infoLogger() << "AT_RANDOM: 0x" << frg::hex_fmt{*value} << frg::endlog; break;
#endif
#ifdef AT_EXECFN
				case AT_EXECFN: mlibc::infoLogger() << "AT_EXECFN: " << reinterpret_cast<const char *>(*value) << frg::endlog; break;
#endif
#ifdef AT_SYSINFO_EHDR
				case AT_SYSINFO_EHDR: mlibc::infoLogger() << "AT_SYSINFO_EHDR: 0x" << frg::hex_fmt{*value} << frg::endlog; break;
#endif
			}
		}

		// TODO: Whitelist auxiliary vector entries here?
		switch(*aux) {
			case AT_PHDR: phdr_pointer = reinterpret_cast<void *>(*value); break;
			case AT_PHENT: phdr_entry_size = *value; break;
			case AT_PHNUM: phdr_count = *value; break;
			case AT_ENTRY: entry_pointer = reinterpret_cast<void *>(*value); break;
			case AT_EXECFN: execfn = reinterpret_cast<const char *>(*value); break;
			case AT_RANDOM: stack_entropy = reinterpret_cast<void*>(*value); break;
			case AT_SECURE: rtldConfig.secureRequired = reinterpret_cast<uintptr_t>(*value); break;
			case AT_PAGESZ: mlibc::page_size = *value; break;
#ifdef AT_SYSINFO_EHDR
			case AT_SYSINFO_EHDR: vdsoBase = reinterpret_cast<uintptr_t>(*value); break;
#endif
		}

		aux += 2;
	}

#ifndef MLIBC_STATIC_BUILD
	globalDebugInterface.base = reinterpret_cast<void*>(ldso_base);

	// Handle the LD_LIBRARY_PATH and LD_PRELOAD environment variables.
	// This is done here as it needs to know if rtldConfig.secureRequired is set.
	if (rtldConfig.secureRequired) {
		if (rtldConfig.debug)
			mlibc::infoLogger() << "rtld: running in secure mode" << frg::endlog;
	} else {
		if (env_ld_library_path) {
			for(auto path : parseList(env_ld_library_path, ":;"))
				libraryPaths->push_back(path);
		}

		if (env_ld_preload)
			*preloads = parseList(env_ld_preload, " :");
	}

	for (const frg::string_view path : parseList(MLIBC_DEFAULT_LIBRARY_PATHS, "\n")) {
		libraryPaths->push_back(path);
		numDefaultLibraryPaths++;
	}

	for (size_t i = 0; i < num_ldso_ctors; i++) {
		if(rtldConfig.debug)
			mlibc::infoLogger() << "ldso: Running own constructor at "
					<< reinterpret_cast<void *>(ldso_ctors[i])
					<< frg::endlog;
		ldso_ctors[i]();
	}

#else
	(void)env_ld_library_path;
	(void)env_ld_preload;
	auto ehdr = reinterpret_cast<elf_ehdr*>(__ehdr_start);
	phdr_pointer = reinterpret_cast<void*>((uintptr_t)ehdr->e_phoff + (uintptr_t)ehdr);
	phdr_entry_size = ehdr->e_phentsize;
	phdr_count = ehdr->e_phnum;
	entry_pointer = reinterpret_cast<void*>(ehdr->e_entry);
#endif
	__ensure(phdr_pointer);
	__ensure(entry_pointer);

	if(rtldConfig.debug)
		mlibc::infoLogger() << "ldso: Executable PHDRs are at " << phdr_pointer
				<< frg::endlog;

	// perform the initial dynamic linking
	initialRepository.initialize();

	globalScope.initialize(true);

	if (vdsoBase)
		setupVdso(vdsoBase);

	// Add the dynamic linker, as well as the exectuable to the repository.
	// We inject the executable first such that it is the first entry in dl_iterate_phdr.
#ifndef MLIBC_STATIC_BUILD
	executableSO = initialRepository->injectObjectFromPhdrs(execfn,
		frg::string<LdsoAllocator> { execfn, getLdsoAllocator() },
		phdr_pointer, phdr_entry_size, phdr_count, entry_pointer, 1);
#else
	executableSO = initialRepository->injectStaticObject(execfn,
			frg::string<LdsoAllocator>{ execfn, getLdsoAllocator() },
			phdr_pointer, phdr_entry_size, phdr_count, entry_pointer, 1);
	globalDebugInterface.base = (void*)executableSO->baseAddress;
#endif

#ifndef MLIBC_STATIC_BUILD
	auto ldso_ehdr = reinterpret_cast<elf_ehdr *>(__ehdr_start);
	auto ldso_phdr = reinterpret_cast<elf_phdr *>(reinterpret_cast<uintptr_t>(ldso_ehdr) + ldso_ehdr->e_phoff);

	uint32_t dynamic_flags = 0;
	for (size_t i = 0; i < ldso_ehdr->e_phnum; ++i) {
		auto phdr = reinterpret_cast<const elf_phdr *>(
			reinterpret_cast<uintptr_t>(ldso_phdr)
			+ i * ldso_ehdr->e_phentsize);
		if (phdr->p_type == PT_DYNAMIC) {
			dynamic_flags = phdr->p_flags;
			break;
		}
	}

	auto ldso_soname = reinterpret_cast<const char *>(ldso_base + strtab_offset + soname_str);
	auto ldso = initialRepository->injectObjectFromDts(ldso_soname,
		frg::string<LdsoAllocator> { getLdsoAllocator() },
		ldso_base, _DYNAMIC, dynamic_flags, 1);

	ldso->phdrPointer = ldso_phdr;
	ldso->phdrCount = ldso_ehdr->e_phnum;
	ldso->phdrEntrySize = ldso_ehdr->e_phentsize;
	ldso->skipRelocation = true;
	ldso->skipInit = true;

	// We can't initialise the ldso object after the executable SO,
	// so we have to set the ldso path after loading both.
	ldso->path = executableSO->interpreterPath;

	// Discover dependencies in a breadth-first search.
	for (size_t i = 0; i < initialRepository->dependencyQueue.size(); i++) {
		auto current = initialRepository->dependencyQueue[i];
		initialRepository->discoverDependenciesFromLoadedObject(current);
		current->dependenciesDiscovered = true;
	}
#endif

	globalDebugInterface.head = &executableSO->linkMap;
	executableSO->inLinkMap = true;
	Loader linker{globalScope.get(), executableSO, true, 1};
	linker.linkObjects(executableSO);

	mlibc::initStackGuard(stack_entropy);

	auto tcb = allocateTcb();
	tcb->tid = earlyTcb.tid;
	if(mlibc::sysdep<TpSet>(mlibc::tcb_to_tp(tcb)))
		__ensure(!"sys_tp_set() failed");

	globalDebugInterface.ver = 1;
	globalDebugInterface.brk = &dl_debug_state;
	globalDebugInterface.state = 0;
	dl_debug_state();

	linker.initObjects(initialRepository.get());

	if(rtldConfig.debug)
		mlibc::infoLogger() << "Leaving ld.so, jump to "
				<< (void *)executableSO->entry << frg::endlog;
	return executableSO->entry;
}

void setDlError(frg::string<LdsoAllocator> error) {
	auto tcb = mlibc::get_current_tcb();
	if(auto entry = dlErrors->get(tcb)) {
		entry->pendingMessage = std::move(error);
		entry->pending = true;
	} else {
		dlErrors->insert(tcb, DlError{
			frg::string<LdsoAllocator>{getLdsoAllocator()}, std::move(error), true
		});
	}
}

void setDlError(const char *file, const char *error) {
	auto message = frg::string<LdsoAllocator>{file, getLdsoAllocator()} + ": ";
	message += error;
	setDlError(std::move(message));
}

extern "C" [[ gnu::visibility("default") ]] void __dlapi_prefork() {
	loaderLock.lock();
}

extern "C" [[ gnu::visibility("default") ]] void __dlapi_postfork_finish() {
	loaderLock.unlock();
}

extern "C" [[ gnu::visibility("default") ]] void __dlapi_postfork_rebind(unsigned int parent_tid) {
	loaderLock.rebind_after_fork(parent_tid);
	if(runtimeTlsMapLock.valid())
		runtimeTlsMapLock->reset_after_fork();
	__mlibc_sysdep_rtld_postfork();
}

extern "C" [[ gnu::visibility("default") ]] uintptr_t *__dlapi_entrystack() {
	return entryStack;
}

extern "C" [[ gnu::visibility("default") ]]
const char *__dlapi_error() {
	frg::unique_lock lock{loaderLock};
	auto entry = dlErrors->get(mlibc::get_current_tcb());
	if(!entry || !entry->pending)
		return nullptr;
	entry->message = std::move(entry->pendingMessage);
	entry->pending = false;
	return entry->message.data();
}

extern "C" [[ gnu::visibility("default") ]]
void *__dlapi_get_tls(struct __abi_tls_entry *entry) {
	return reinterpret_cast<char *>(accessDtvIndex(entry->index)) + entry->offset;
}

extern "C" [[ gnu::visibility("default") ]]
const mlibc::RtldConfig &__dlapi_get_config() {
	return rtldConfig;
}

extern "C" [[ gnu::visibility("default") ]] void __dlapi_exit() {
	frg::unique_lock lock{loaderLock};
	initialRepository->destructObjects();
}

#if __MLIBC_POSIX_OPTION

extern "C" [[ gnu::visibility("default") ]]
void *__dlapi_open(const char *file, int flags, void *returnAddress) {
	frg::unique_lock lock{loaderLock};
	if (rtldConfig.debug)
		mlibc::infoLogger() << "rtld: __dlapi_open(" << (file ? file : "nullptr") << ")" << frg::endlog;

	if (flags & RTLD_DEEPBIND)
		mlibc::infoLogger() << "rtld: dlopen(RTLD_DEEPBIND) is unsupported" << frg::endlog;

	if(!file)
		return executableSO;

	auto rts = rtsCounter++;

	auto objectName = frg::string_view{file};
	auto lastSlash = objectName.find_last('/');
	if (lastSlash != static_cast<size_t>(-1))
		objectName = objectName.sub_string(lastSlash + 1, objectName.size() - (lastSlash + 1));

	SharedObject *object = initialRepository->findLoadedObject(objectName);
	if (object && object->globalRts == 0 && (flags & RTLD_GLOBAL)) {
		// The object was opened with RTLD_LOCAL, but we are called with RTLD_GLOBAL.
		// According to the man page, we should promote to the global scope here.
		object->globalRts = rts;
		globalScope->appendObject(object);
	} else if ((flags & RTLD_NOLOAD) == 0) {
		bool isGlobal = flags & RTLD_GLOBAL;
		Scope *newScope = isGlobal ? globalScope.get() : nullptr;

		frg::expected<LinkerError, SharedObject *> objectResult;
		if (frg::string_view{file}.find_first('/') == size_t(-1)) {
			// In order to know which RUNPATH / RPATH to process, we must find the calling object.
			SharedObject *origin = initialRepository->findCaller(returnAddress);
			if (!origin) {
				// When we can't find the origin, assume it's the main executable (copies glibc behavior)
				origin = executableSO;
			}

			objectResult = initialRepository->requestObjectWithName(file, origin, newScope, !isGlobal, rts);
		} else {
			objectResult = initialRepository->requestObjectAtPath(file, newScope, !isGlobal, rts);
		}

		if(!objectResult) {
			switch (objectResult.error()) {
			case LinkerError::success:
				__builtin_unreachable();
			case LinkerError::notFound:
				setDlError(file, "Cannot locate requested DSO");
				break;
			case LinkerError::fileTooShort:
				setDlError(file, "File too short");
				break;
			case LinkerError::notElf:
				setDlError(file, "File is not an ELF file");
				break;
			case LinkerError::wrongElfType:
				setDlError(file, "File has wrong ELF type");
				break;
			case LinkerError::outOfMemory:
				setDlError(file, "Out of memory");
				break;
			case LinkerError::invalidProgramHeader:
				setDlError(file, "File has invalid program header");
				break;
			case LinkerError::noOpen:
				setDlError(file, "Shared object cannot be opened with dlopen()");
				break;
			case LinkerError::pie:
				setDlError(file, "Cannot dynamically load position-independent executable");
				break;
			}
			return nullptr;
		}

		object = objectResult.value();
		initialRepository->discoverDependenciesFromLoadedObject(object);
		for (size_t i = 0; i < initialRepository->dependencyQueue.size(); i++) {
			auto current = initialRepository->dependencyQueue[i];
			if(!current->dependenciesDiscovered) {
				initialRepository->discoverDependenciesFromLoadedObject(current);
				current->dependenciesDiscovered = true;
			}
		}

		Loader linker{object->localScope, nullptr, false, rts};
		linker.linkObjects(object);
		linker.initObjects(initialRepository.get());
	}

	dl_debug_state();

	return object;
}

extern "C" [[ gnu::visibility("default") ]]
void *__dlapi_resolve(void *handle, const char *string, void *returnAddress, const char *version) {
	frg::unique_lock lock{loaderLock};
	if (rtldConfig.debug) {
		const char *name;
		bool quote = false;
		if (handle == RTLD_DEFAULT) {
			name = "RTLD_DEFAULT";
		} else if (handle == RTLD_NEXT) {
			name = "RTLD_NEXT";
		} else {
			name = ((SharedObject *)handle)->name.data();
			quote = true;
		}

		mlibc::infoLogger() << "rtld: __dlapi_resolve(" << (quote ? "\"" : "") << name
			<< (quote ? "\"" : "") << ", \"" << string << "\")" << frg::endlog;
	}

	frg::optional<ObjectSymbol> target;
	frg::optional<SymbolVersion> targetVersion = frg::null_opt;

	if(version)
		targetVersion = SymbolVersion{version};

	if (handle == RTLD_DEFAULT) {
		SharedObject *origin = initialRepository->findCaller(returnAddress);
		if (!origin)
			mlibc::panicLogger() << "rtld: unable to determine calling object of dlsym "
				<< "(ra = " << returnAddress << ")" << frg::endlog;

		if (origin->symbolicResolution)
			target = resolveInObject(origin, string, targetVersion);

		if (!target)
			target = globalScope->resolveSymbol(string, 0, 0, targetVersion);
	} else if (handle == RTLD_NEXT) {
		SharedObject *origin = initialRepository->findCaller(returnAddress);
		if (!origin) {
			mlibc::panicLogger() << "rtld: unable to determine calling object of dlsym "
				<< "(ra = " << returnAddress << ")" << frg::endlog;
		}

		target = Scope::resolveGlobalOrLocalNext(*globalScope, origin->localScope, string, origin, targetVersion);
	} else {
		// POSIX does not unambiguously state how dlsym() is supposed to work; it just
		// states that "The symbol resolution algorithm used shall be dependency order
		// as described in dlopen()".
		//
		// Linux libc's lookup the symbol in the given DSO and all of its dependencies
		// in breadth-first order. That is also what we implement here.
		//
		// Note that this *differs* from the algorithm that is used for relocations
		// (since the algorithm used for relocations takes (i) the global scope,
		// and (ii) the local scope of the DSO into account (which can contain more objects
		// than just the dependencies of the DSO, if the DSO was loaded as a dependency
		// of a dlopen()ed DSO).

		frg::vector<SharedObject *, LdsoAllocator> queue{getLdsoAllocator()};

		struct Token { };
		frg::hash_map<
				SharedObject *, Token,
				frg::hash<SharedObject *>, LdsoAllocator
		> visited{frg::hash<SharedObject *>{}, getLdsoAllocator()};

		auto root = reinterpret_cast<SharedObject *>(handle);
		visited.insert(root, Token{});
		queue.push_back(root);

		for(size_t i = 0; i < queue.size(); i++) {
			auto current = queue[i];

			target = resolveInObject(current, string, targetVersion);
			if(target)
				break;

			for(auto dep : current->dependencies) {
				if(visited.get(dep))
					continue;
				visited.insert(dep, Token{});
				queue.push_back(dep);
			}
		}
	}

	if (!target) {
		if (rtldConfig.debug)
			mlibc::infoLogger() << "rtld: could not resolve \"" << string << "\"" << frg::endlog;

		setDlError(frg::string<LdsoAllocator>{"Cannot resolve requested symbol", getLdsoAllocator()});
		return nullptr;
	}
	return reinterpret_cast<void *>(target->virtualAddress());
}

extern "C" [[gnu::visibility("default")]]
void *__dlapi_vdsosym(const char *string, const char *version) {
	if (!string)
		return nullptr;

	if (!vdsoBase)
		return nullptr;

	if (rtldConfig.debug)
		mlibc::infoLogger() << "rtld: __dlapi_vdsosym(\"" << string << "\", "
		                    << (version ? "\"" : "") << (version ? version : "nullptr")
		                    << (version ? "\"" : "") << ")" << frg::endlog;

	auto ehdr = reinterpret_cast<elf_ehdr *>(vdsoBase);
	elf_dyn *dynamic = nullptr;
	uintptr_t actual_base = 0;

	for (size_t i = 0; i < ehdr->e_phnum; i++) {
		auto phdr = reinterpret_cast<elf_phdr *>(vdsoBase + ehdr->e_phoff + i * ehdr->e_phentsize);
		// On x86_64 Linux, this appears to be equal to the vDSO base, but on other platforms like
		// aarch64 it is 0, and the actual address is already relocated.
		if (phdr->p_type == PT_LOAD)
			actual_base = vdsoBase - phdr->p_vaddr + phdr->p_offset;
		if (phdr->p_type == PT_DYNAMIC)
			dynamic = reinterpret_cast<elf_dyn *>(vdsoBase + phdr->p_offset);
	}

	size_t symtab_size = 0;
	elf_sym* symtab = nullptr;
	const char* strtab = nullptr;

	while (dynamic->d_tag != DT_NULL) {
		switch (dynamic->d_tag) {
			case DT_SYMTAB:
				symtab = reinterpret_cast<elf_sym*>(actual_base + dynamic->d_un.d_ptr);
				break;
			case DT_STRTAB:
				strtab = reinterpret_cast<const char*>(actual_base + dynamic->d_un.d_ptr);
				break;
			case DT_HASH:
				symtab_size = reinterpret_cast<SystemVHashTableHeader*>(actual_base + dynamic->d_un.d_ptr)->nChain;
				break;
		}
		dynamic++;
	}

	if (!symtab_size || !symtab || !strtab)
		return nullptr;

	for (size_t i = 0; i < symtab_size; i++) {
		// Check if this symbol has one of the accepted types and binds.
		if (!(1 << ELF_ST_TYPE(symtab[i].st_info) & (1 << STT_NOTYPE | 1 << STT_OBJECT | 1 << STT_FUNC)))
			continue;

		if (!(1 << ELF_ST_BIND(symtab[i].st_info) & (1 << STB_GLOBAL | 1 << STB_WEAK | 1 << STB_GNU_UNIQUE)))
			continue;

		if (frg::string_view {string} != frg::string_view {&strtab[symtab[i].st_name]})
			continue;

		// TODO: Symbol versioning

		uintptr_t addr = actual_base + symtab[i].st_value;
		if (ELF_ST_TYPE(symtab[i].st_info) == STT_GNU_IFUNC)
			addr = reinterpret_cast<uintptr_t (*)()>(addr)();
		return reinterpret_cast<void *>(addr);
	}

	return nullptr;
}

extern "C" [[ gnu::visibility("default") ]]
int __dlapi_reverse(const void *ptr, __dlapi_symbol *info) {
	frg::unique_lock lock{loaderLock};
	if (rtldConfig.debug)
		mlibc::infoLogger() << "rtld: __dlapi_reverse(" << ptr << ")" << frg::endlog;

	for(size_t i = 0; i < initialRepository->loadedObjects.size(); i++) {
		auto object = initialRepository->loadedObjects[i];
		if (!object->dynamic)
			continue;

		auto eligible = [&] (ObjectSymbol cand) {
			if(cand.symbol()->st_shndx == SHN_UNDEF)
				return false;

			auto bind = ELF_ST_BIND(cand.symbol()->st_info);
			if(bind != STB_GLOBAL && bind != STB_WEAK)
				return false;

			return true;
		};

		size_t start_symbols =  0;
		size_t num_symbols =  0;
		const uint32_t *xlat = nullptr;

		if(object->hashStyle == HashStyle::systemV) {
			auto hash_table = (Elf64_Word *)(object->baseAddress + object->hashTableOffset);

			// nchain == number of symtab entries
			num_symbols = hash_table[1];
		} else if(object->hashStyle == HashStyle::gnu || object->hashStyle == HashStyle::mipsXHASH) {
			size_t last_sym = 0;

			auto hash_table = reinterpret_cast<GnuHashTableHeader *>(object->baseAddress + object->hashTableOffset);
			auto bucket = reinterpret_cast<uint32_t *>(uintptr_t(hash_table) + sizeof(*hash_table) + (hash_table->bloomSize * sizeof(elf_addr)));
			auto chains = reinterpret_cast<uint32_t *>(uintptr_t(bucket) + hash_table->nBuckets * 4);

			#ifdef __mips__
			if (object->hashStyle == HashStyle::mipsXHASH) {
				__ensure(object->mipsSymtabno);
				__ensure(*object->mipsSymtabno >= hash_table->symbolOffset);
				xlat = chains + (*object->mipsSymtabno - hash_table->symbolOffset);
			}
			#else
			__ensure(object->hashStyle != HashStyle::mipsXHASH);
			#endif

			// A bucket holds the first symbol of its chain, or 0 if the chain is empty.
			// The chain that starts last ends at the last symbol.
			for(size_t i = 0; i < hash_table->nBuckets; i++) {
				if(last_sym < bucket[i])
					last_sym = bucket[i];
			}

			start_symbols = hash_table->symbolOffset;
			num_symbols = start_symbols;
			// If all chains are empty, the table has no symbols.
			if(last_sym) {
				while(!(chains[last_sym - hash_table->symbolOffset] & 1))
					last_sym++;
				num_symbols = last_sym + 1;
			}
		} else {
			__ensure(!"unexpected hash style!");
		}

		for(size_t i = start_symbols; i < num_symbols; i++) {
			auto symbol_index = xlat ? xlat[i - start_symbols] : i;
			ObjectSymbol cand{object, (elf_sym *)(object->baseAddress
					+ object->symbolTableOffset + symbol_index * sizeof(elf_sym))};
			if(eligible(cand) && cand.contains(reinterpret_cast<uintptr_t>(ptr))) {
				if (rtldConfig.debug)
					mlibc::infoLogger() << "rtld: Found symbol " << cand.getString() << " in object "
							<< object->path << frg::endlog;

				info->file = object->path.data();
				info->base = reinterpret_cast<void *>(object->baseAddress);
				info->symbol = cand.getString();
				info->address = reinterpret_cast<void *>(cand.virtualAddress());
				info->elf_symbol = cand.symbol();
				info->link_map = &object->linkMap;
				return 0;
			}
		}
	}

	// Not found, find the DSO it should be in.
	for(size_t i = 0; i < initialRepository->loadedObjects.size(); i++) {
		auto object = initialRepository->loadedObjects[i];

		for(size_t j = 0; j < object->phdrCount; j++) {
			auto phdr = (elf_phdr *)((uintptr_t)object->phdrPointer + j * object->phdrEntrySize);
			if(phdr->p_type != PT_LOAD) {
				continue;
			}
			uintptr_t start = object->baseAddress + phdr->p_vaddr;
			uintptr_t end = start + phdr->p_memsz;
			if(reinterpret_cast<uintptr_t>(ptr) >= start && reinterpret_cast<uintptr_t>(ptr) < end) {
				if (rtldConfig.debug)
					mlibc::infoLogger() << "rtld: Found DSO " << object->path << frg::endlog;
				info->file = object->path.data();
				info->base = reinterpret_cast<void *>(object->baseAddress);
				info->symbol = nullptr;
				info->address = nullptr;
				info->elf_symbol = nullptr;
				info->link_map = &object->linkMap;
				return 0;
			}
		}
	}

	if (rtldConfig.debug)
		mlibc::infoLogger() << "rtld: Could not find symbol in __dlapi_reverse()" << frg::endlog;

	return -1;
}

extern "C" [[ gnu::visibility("default") ]]
int __dlapi_close(void *) {
	frg::unique_lock lock{loaderLock};
	if (rtldConfig.debug)
		mlibc::infoLogger() << "mlibc: dlclose() is a no-op" << frg::endlog;
	return 0;
}

#endif

extern "C" [[ gnu::visibility("default") ]]
int __dlapi_iterate_phdr(int (*callback)(struct dl_phdr_info *, size_t, void*), void *data) {
	frg::unique_lock lock{loaderLock};
	int last_return = 0;
	auto numObjects = initialRepository->loadedObjects.size();
	for (size_t i = 0; i < numObjects; i++) {
		auto object = initialRepository->loadedObjects[i];
		struct dl_phdr_info info;
		info.dlpi_addr = object->baseAddress;

		if(object->isMainObject) {
			info.dlpi_name = "";
		} else if(!object->path.empty()) {
			info.dlpi_name = object->path.data();
		} else {
			info.dlpi_name = object->name.data();
		}
		info.dlpi_phdr = static_cast<ElfW(Phdr)*>(object->phdrPointer);
		info.dlpi_phnum = object->phdrCount;
		info.dlpi_adds = rtsCounter;
		info.dlpi_subs = 0; // TODO(geert): implement dlclose().
		info.dlpi_tls_modid = object->tlsIndex;
		info.dlpi_tls_data = tryAccessDtv(object);

		last_return = callback(&info, sizeof(struct dl_phdr_info), data);
		if(last_return)
			return last_return;
	}

	return last_return;
}

extern "C" [[ gnu::visibility("default") ]]
void __dlapi_enter(uintptr_t *entry_stack) {
#if MLIBC_STATIC_BUILD
	interpreterMain(entry_stack);
#else
	(void)entry_stack;
#endif
}

#if __MLIBC_GLIBC_OPTION

extern "C" [[gnu::visibility("default")]] int __dlapi_find_object(void *address, dl_find_object *result) {
	frg::unique_lock lock{loaderLock};
	for (const SharedObject *object : initialRepository->loadedObjects) {
		bool found_address = false;
		uintptr_t map_start = UINTPTR_MAX;
		uintptr_t map_end = 0;
		void *eh_frame = nullptr;

		for (size_t j = 0; j < object->phdrCount; j++) {
			auto phdr = reinterpret_cast<elf_phdr *>(
			    reinterpret_cast<uintptr_t>(object->phdrPointer) + j * object->phdrEntrySize
			);
			if (phdr->p_type == DLFO_EH_SEGMENT_TYPE) {
				eh_frame = reinterpret_cast<void *>(object->baseAddress + phdr->p_vaddr);
				continue;
			}

			if (phdr->p_type != PT_LOAD)
				continue;

			uintptr_t start = object->baseAddress + phdr->p_vaddr;
			uintptr_t end = start + phdr->p_memsz;
			if (reinterpret_cast<uintptr_t>(address) >= start
			    && reinterpret_cast<uintptr_t>(address) < end)
				found_address = true;

			map_start = std::min(map_start, start);
			map_end = std::max(map_end, end);
		}

		if (!found_address)
			continue;

		if (object->inLinkMap)
			result->dlfo_link_map = (link_map *)&object->linkMap;
		else
			result->dlfo_link_map = nullptr;

		result->dlfo_flags = 0;
		result->dlfo_eh_frame = eh_frame;
		result->dlfo_map_start = reinterpret_cast<void *>(map_start);
		result->dlfo_map_end = reinterpret_cast<void *>(map_end);

// TODO: fill these fields with proper values
#if DLFO_STRUCT_HAS_EH_DBASE
		mlibc::infoLogger()
		    << "mlibc: _dl_find_object dlfo_eh_dbase is not implemented and always returns NULL"
		    << frg::endlog;
		result->dlfo_eh_dbase = nullptr;
#endif // DLFO_STRUCT_HAS_EH_DBASE
#if DLFO_STRUCT_HAS_EH_COUNT
		mlibc::infoLogger()
		    << "mlibc: _dl_find_object dlfo_eh_count is not implemented and always returns 0"
		    << frg::endlog;
		result->dlfo_eh_count = 0;
#endif // DLFO_STRUCT_HAS_EH_COUNT

		return 0;
	}

	return -1;
}

#if !defined(MLIBC_STATIC_BUILD)
extern "C" [[gnu::visibility("default"), gnu::alias("__dlapi_find_object")]] int _dl_find_object(void *address, dl_find_object *result);
#endif

#endif // __MLIBC_GLIBC_OPTION

uintptr_t *rtld_auxvector() {
	// Find the auxiliary vector by skipping args and environment.
	auto aux = entryStack;
	aux += *aux + 1; // Skip argc and all arguments
	__ensure(!*aux);
	aux++;
	while(*aux) // Now, we skip the environment.
		aux++;
	aux++;

	return aux;
}

// XXX(qookie):
// This is here because libgcc will call into __getauxval on glibc Linux
// (which is what it believes we are due to the aarch64-linux-gnu toolchain)
// in order to find AT_HWCAP to discover if LSE atomics are supported.
//
// This is not necessary on a custom Linux toolchain and is purely an artifact of
// using the host toolchain.

// __gnu_linux__ is the define checked by libgcc
#if defined(__aarch64__) && defined(__gnu_linux__) && !defined(MLIBC_STATIC_BUILD)

extern "C" unsigned long __getauxval(unsigned long type) {
	auto aux = rtld_auxvector();
	__ensure(aux);

	// Parse the auxiliary vector.
	while(true) {
		auto value = aux + 1;
		if(*aux == AT_NULL) {
			return 0;
		}else if(*aux == type) {
			return *value;
		}
		aux += 2;
	}
}

#endif
