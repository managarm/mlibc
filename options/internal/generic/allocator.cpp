
#include <string.h>

#include <bits/ensure.h>
#include <frg/eternal.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/arch-defs.hpp>
#include <internal-config.h>

// --------------------------------------------------------
// VirtualAllocator
// --------------------------------------------------------

#ifdef MLIBC_BUILDING_RTLD

uintptr_t VirtualAllocator::map(size_t length) {
	void *ptr;
	__ensure(!mlibc::sysdep<AnonAllocate>(length, &ptr));
	return (uintptr_t)ptr;
}

void VirtualAllocator::unmap(uintptr_t address, size_t length) {
	__ensure(!mlibc::sysdep<AnonFree>((void *)address, length));
}

// --------------------------------------------------------
// RTLD Allocator
// --------------------------------------------------------

struct LdsoAllocatorPackage {
	LdsoAllocatorPackage()
	: heap{virtualAllocator}, singleton{&heap} {}

	VirtualAllocator virtualAllocator;
	LdsoPool heap;
	LdsoAllocator singleton;
};

constinit mlibc::lazy_eternal<LdsoAllocatorPackage> global_ldso_allocator_package;

LdsoAllocator &getLdsoAllocator() {
	return global_ldso_allocator_package.get().singleton;
}

#else // MLIBC_BUILDING_RTLD

void *ShardedSlabBasePolicy::map(size_t size) {
	void *ptr;
	__ensure(!mlibc::sysdep<AnonAllocate>(size, &ptr));
	return ptr;
}

void ShardedSlabBasePolicy::unmap(void *ptr, size_t size) {
	__ensure(!mlibc::sysdep<AnonFree>(ptr, size));
}

#if !MLIBC_DEBUG_ALLOCATOR

// --------------------------------------------------------
// Globals
// --------------------------------------------------------

// Domain shared by all thread-local allocators.
constinit mlibc::lazy_eternal<MemoryDomain> global_memory_domain;

namespace {

// Chunks point into the pool that owns them and other threads can free the objects of a thread
// that already exited. Hence, pools are never destroyed; new threads recycle them instead.
struct MemoryPoolSlot {
	MemoryPoolSlot()
	: pool{&global_memory_domain.get()} {}

	MemoryPool pool;
	// Protected by parked_pools_lock.
	MemoryPoolSlot *next_parked{nullptr};
};

constinit FutexLock parked_pools_lock;
// Pools of exited threads.
constinit MemoryPoolSlot *parked_pools = nullptr;

constinit thread_local MemoryPoolSlot *thread_pool_slot = nullptr;

MemoryPoolSlot *acquirePoolSlot() {
	{
		frg::unique_lock lock{parked_pools_lock};
		if (auto slot = parked_pools) {
			parked_pools = slot->next_parked;
			return slot;
		}
	}

	void *ptr;
	size_t size = (sizeof(MemoryPoolSlot) + mlibc::page_size - 1) & ~(mlibc::page_size - 1);
	__ensure(!mlibc::sysdep<AnonAllocate>(size, &ptr));
	return new (ptr) MemoryPoolSlot;
}

} // namespace

MemoryPool &getMemoryPool() {
	auto slot = thread_pool_slot;
	if (!slot) [[unlikely]] {
		slot = acquirePoolSlot();
		thread_pool_slot = slot;
	}
	return slot->pool;
}

namespace mlibc {

void park_thread_memory_pool() {
	auto slot = thread_pool_slot;
	if (!slot)
		return;
	thread_pool_slot = nullptr;

	frg::unique_lock lock{parked_pools_lock};
	slot->next_parked = parked_pools;
	parked_pools = slot;
}

void reset_memory_pools_after_fork() {
	parked_pools_lock.reset_after_fork();
}

} // namespace mlibc

constinit mlibc::lazy_eternal<MemoryAllocator> global_allocator;

MemoryAllocator &getAllocator() {
	return global_allocator.get();
}

#else

namespace {
	struct AllocatorMeta {
		size_t allocatedSize;
		size_t pagesSize;
		frg::array<uint64_t, 4> magic;
	};

	constexpr frg::array<uint64_t, 4> allocatorMagic {
		0x6d4bbb9f3446e83f, 0x25e213a7a7f9f954,
		0x1a3c667586538bef, 0x994f34ff71c090bc
	};
} // namespace anonymous

// Turn vm_unmap calls in free into vm_map(..., PROT_NONE, ...) calls to prevent
// those addresses from being reused. This is useful for detecting situations like this:
// 1. Allocate object X at address Y
// 2. Do some computation using object X
// 3. Free object X at address Y
// 4. Allocate object Z at address W, and it so happens that W == Y
// 5. Try to use object X, but the memory which was backing it now contains object Z
constexpr bool neverReleaseVa = false;
constexpr bool logAllocations = false;

// Area before the returned allocated block (which exists due to us offseting
// the block to be as close to the edge of a page).
constexpr uint8_t offsetAreaValue = 'A';
// Area which we return a pointer to in allocate and reallocate.
constexpr uint8_t allocatedAreaValue = 'B';
// Area after the allocated block, which exists due to the alignment constraints.
constexpr uint8_t alignmentAreaValue = 'C';
// Remaining area within the metadata page after the metadata.
constexpr uint8_t metaAreaValue = 'D';

// Alignment of the returned memory.
// TODO(qookie): Eventually accept alignment as an argument of allocate.
constexpr size_t pointerAlignment = 16;

// TODO(qookie): Support this. Perhaps by overallocating by 2x and then picking
// an offset that guarantees the desired alignment.
static_assert(pointerAlignment <= 4096, "Pointer aligment of more than 4096 bytes is unsupported");
static_assert(!(pointerAlignment & (pointerAlignment - 1)),
		"Pointer aligment must be a power of 2");

void *MemoryAllocator::allocate(size_t size) {
	size_t pg_size = (size + size_t{mlibc::page_size - 1}) & ~size_t{mlibc::page_size - 1};
	size_t offset = (pg_size - size) & ~size_t{pointerAlignment - 1};

	void *ptr;

	// Two extra pages for metadata in front and guard page at the end
	// Reserve the whole region as PROT_NONE...
	if (int e = mlibc::sysdep<VmMap>(nullptr, pg_size + mlibc::page_size * 2, PROT_NONE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0, &ptr))
		mlibc::panicLogger() << "sys_vm_map failed in MemoryAllocator::allocate (errno " << e << ")" << frg::endlog;

	// ...Then replace pages to make them accessible, excluding the guard page
	if (int e = mlibc::sysdep<VmMap>(ptr, pg_size + mlibc::page_size, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE | MAP_FIXED, -1, 0, &ptr))
		mlibc::panicLogger() << "sys_vm_map failed in MemoryAllocator::allocate (errno " << e << ")" << frg::endlog;

	void *meta = ptr;
	void *out_page = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(ptr) + mlibc::page_size);
	void *out = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(out_page) + offset);
	void *out_align_area = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(out) + size);

	AllocatorMeta metaData{size, pg_size, allocatorMagic};

	memset(meta, metaAreaValue, mlibc::page_size);
	memcpy(meta, &metaData, sizeof(AllocatorMeta));

	memset(out_page, offsetAreaValue, offset);
	memset(out, allocatedAreaValue, size);
	memset(out_align_area, alignmentAreaValue, pg_size - offset - size);

	if constexpr (logAllocations)
		mlibc::infoLogger() << "MemoryAllocator::allocate(" << size << ") = " << out << frg::endlog;

	return out;
}

void *MemoryAllocator::allocate(size_t size, size_t alignment) {
	// The debug allocator is not alignment-aware.
	auto p = allocate(alignment > size ? alignment : size);
	__ensure(!(reinterpret_cast<uintptr_t>(p) & (alignment - 1)));
	return p;
}

void MemoryAllocator::free(void *ptr) {
	if (!ptr)
		return;

	if constexpr (logAllocations)
		mlibc::infoLogger() << "MemoryAllocator::free(" << ptr << ")" << frg::endlog;

	uintptr_t page_addr = reinterpret_cast<uintptr_t>(ptr) & ~size_t{mlibc::page_size - 1};
	AllocatorMeta *meta = reinterpret_cast<AllocatorMeta *>(page_addr - mlibc::page_size);

	if (meta->magic != allocatorMagic)
		mlibc::panicLogger() << "Invalid allocator metadata magic in MemoryAllocator::free" << frg::endlog;

	deallocate(ptr, meta->allocatedSize);
}

void MemoryAllocator::deallocate(void *ptr, size_t size) {
	if (!ptr)
		return;

	if constexpr (logAllocations)
		mlibc::infoLogger() << "MemoryAllocator::deallocate(" << ptr << ", " << size << ")" << frg::endlog;

	uintptr_t page_addr = reinterpret_cast<uintptr_t>(ptr) & ~size_t{mlibc::page_size - 1};
	AllocatorMeta *meta = reinterpret_cast<AllocatorMeta *>(page_addr - mlibc::page_size);

	if (meta->magic != allocatorMagic)
		mlibc::panicLogger() << "Invalid allocator metadata magic in MemoryAllocator::deallocate" << frg::endlog;

	if (size != meta->allocatedSize)
		mlibc::panicLogger() << "Invalid allocated size in metadata in MemoryAllocator::deallocate (given " << size << ", stored " << meta->allocatedSize << ")" << frg::endlog;

	if constexpr (neverReleaseVa) {
		void *unused;
		if (int e = mlibc::sysdep<VmMap>(meta, meta->pagesSize + mlibc::page_size * 2, PROT_NONE, MAP_ANONYMOUS | MAP_PRIVATE | MAP_FIXED, -1, 0, &unused))
			mlibc::panicLogger() << "sys_vm_map failed in MemoryAllocator::deallocate (errno " << e << ")" << frg::endlog;
	} else {
		if (int e = mlibc::sysdep<VmUnmap>(meta, meta->pagesSize + mlibc::page_size * 2))
			mlibc::panicLogger() << "sys_vm_unmap failed in MemoryAllocator::deallocate (errno " << e << ")" << frg::endlog;
	}
}

void *MemoryAllocator::reallocate(void *ptr, size_t size) {
	if (!size) {
		free(ptr);
		return nullptr;
	}

	void *newArea = allocate(size);

	if (ptr) {
		uintptr_t page_addr = reinterpret_cast<uintptr_t>(ptr) & ~size_t{mlibc::page_size - 1};
		AllocatorMeta *meta = reinterpret_cast<AllocatorMeta *>(page_addr - mlibc::page_size);

		if (meta->magic != allocatorMagic)
			mlibc::panicLogger() << "Invalid allocator metadata magic in MemoryAllocator::reallocate" << frg::endlog;

		memcpy(newArea, ptr, frg::min(meta->allocatedSize, size));

		deallocate(ptr, meta->allocatedSize);
	}

	if constexpr (logAllocations)
		mlibc::infoLogger() << "MemoryAllocator::reallocate(" << ptr << ", " << size << ") = " << newArea << frg::endlog;

	return newArea;
}

size_t MemoryAllocator::get_size(void *ptr) {
	if constexpr (logAllocations)
		mlibc::infoLogger() << "MemoryAllocator::get_size(" << ptr << ")" << frg::endlog;

	uintptr_t page_addr = reinterpret_cast<uintptr_t>(ptr) & ~size_t{mlibc::page_size - 1};
	AllocatorMeta *meta = reinterpret_cast<AllocatorMeta *>(page_addr - mlibc::page_size);

	if (meta->magic != allocatorMagic)
		mlibc::panicLogger() << "Invalid allocator metadata magic in MemoryAllocator::get_size" << frg::endlog;

	return meta->allocatedSize;
}

constinit mlibc::lazy_eternal<MemoryAllocator> global_debug_allocator;

MemoryAllocator &getAllocator() {
	return global_debug_allocator.get();
}

namespace mlibc {

void park_thread_memory_pool() {}

void reset_memory_pools_after_fork() {}

} // namespace mlibc

#endif /* !MLIBC_DEBUG_ALLOCATOR */

#endif /* MLIBC_BUILDING_RTLD */
