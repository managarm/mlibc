#include <cstddef>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>

#include <frg/manual_box.hpp>
#include <frg/string.hpp>
#include <hel-syscalls.h>
#include <hel.h>

#include <fs.frigg_bragi.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <posix.frigg_bragi.hpp>

#include <protocols/posix/data.hpp>
#include <protocols/posix/supercalls.hpp>

// --------------------------------------------------------
// POSIX I/O functions.
// --------------------------------------------------------

HelHandle posixLane;
posix::FdSlot *fileTable;

extern "C" [[gnu::visibility("hidden")]] void abort() {
	mlibc::panicLogger() << "rtld: abort() called" << frg::endlog;
	__builtin_unreachable();
}

void cacheFileTable() {
	if (fileTable)
		return;

	posix::ManagarmProcessData data;
	HEL_CHECK(
	    helSyscall2(kHelCallSuper + posix::superGetProcessData, reinterpret_cast<HelWord>(&data), sizeof(posix::ManagarmProcessData))
	);
	posixLane = data.posixLane;
	fileTable = data.fileTable;
}

template <typename T>
T load(void *ptr) {
	T result;
	memcpy(&result, ptr, sizeof(T));
	return result;
}

// This Queue implementation is more simplistic than the ones in mlibc and helix.
struct Queue {
	Queue() : _handle{kHelNullHandle}, _retrieveChunk{0}, _tailChunk{0}, _lastProgress{0},
	          _pendingNotify{0}, _sqCurrentChunk{0}, _sqProgress{0}, _chunkSize{4096} {
		HelQueueParameters params{.flags = 0, .numChunks = 2, .chunkSize = 4096, .numSqChunks = 2};
		HEL_CHECK(helCreateQueue(&params, &_handle));

		auto chunksOffset = (sizeof(HelQueue) + 63) & ~size_t(63);
		auto reservedPerChunk = (sizeof(HelChunk) + params.chunkSize + 63) & ~size_t(63);
		auto totalChunks = params.numChunks + params.numSqChunks;
		auto overallSize = chunksOffset + totalChunks * reservedPerChunk;

		void *mapping;
		HEL_CHECK(helMapMemory(
		    _handle,
		    kHelNullHandle,
		    nullptr,
		    0,
		    (overallSize + 0xFFF) & ~size_t(0xFFF),
		    kHelMapProtRead | kHelMapProtWrite,
		    &mapping
		));

		_queue = reinterpret_cast<HelQueue *>(mapping);
		auto chunksPtr = reinterpret_cast<std::byte *>(mapping) + chunksOffset;
		for (unsigned int i = 0; i < 2; ++i)
			_chunks[i] = reinterpret_cast<HelChunk *>(chunksPtr + i * reservedPerChunk);
		// SQ chunks are after CQ chunks.
		for (unsigned int i = 0; i < 2; ++i)
			_sqChunks[i] = reinterpret_cast<HelChunk *>(chunksPtr + (2 + i) * reservedPerChunk);

		// Reset all CQ chunks.
		for (unsigned int i = 0; i < 2; ++i) {
			_chunks[i]->next = 0;
			_chunks[i]->progressFutex = 0;
		}

		// Set cqFirst to the initial chunk.
		__atomic_store_n(&_queue->cqFirst, 0 | kHelNextPresent, __ATOMIC_RELEASE);

		// Supply the remaining CQ chunks.
		_tailChunk = 0;
		for (unsigned int i = 1; i < 2; ++i) {
			__atomic_store_n(&_chunks[_tailChunk]->next, i | kHelNextPresent, __ATOMIC_RELEASE);
			_tailChunk = i;
		}
		_wakeHeadFutex();

		// Initialize SQ state.
		auto sqFirst = __atomic_load_n(&_queue->sqFirst, __ATOMIC_ACQUIRE);
		_sqCurrentChunk = sqFirst & ~kHelNextPresent;
		_sqProgress = 0;
	}

	Queue(const Queue &) = delete;

	Queue &operator=(const Queue &) = delete;

	HelHandle getHandle() { return _handle; }

	// Push an element to the submission queue using a gather list.
	void pushSq(uint32_t opcode, uintptr_t context, const void *const *segments,
	            const size_t *segmentSizes, size_t numSegments) {
		size_t dataLength = 0;
		for (size_t i = 0; i < numSegments; ++i)
			dataLength += segmentSizes[i];

		auto elementSize = sizeof(HelElement) + dataLength;

		// Check if we need to move to the next SQ chunk.
		if (_sqProgress + elementSize > _chunkSize) {
			// Wait for next chunk to become available.
			int nextWord;
			while (true) {
				nextWord = __atomic_load_n(&_sqChunks[_sqCurrentChunk - 2]->next, __ATOMIC_ACQUIRE);
				if (nextWord & kHelNextPresent)
					break;
				auto notify = __atomic_load_n(&_queue->userNotify, __ATOMIC_RELAXED);
				if (!(notify & kHelUserNotifySupplySqChunks)) {
					HEL_CHECK(helDriveQueue(_handle, 0, 0));
				} else {
					__atomic_fetch_and(&_queue->userNotify, ~kHelUserNotifySupplySqChunks, __ATOMIC_ACQUIRE);
				}
			}

			// Mark current chunk as done.
			__atomic_store_n(&_sqChunks[_sqCurrentChunk - 2]->progressFutex,
			                 _sqProgress | kHelProgressDone, __ATOMIC_RELEASE);

			// Signal the kernel.
			auto futex = __atomic_fetch_or(&_queue->kernelNotify, kHelKernelNotifySqProgress, __ATOMIC_RELEASE);
			if (!(futex & kHelKernelNotifySqProgress))
				HEL_CHECK(helDriveQueue(_handle, 0, 0));

			_sqCurrentChunk = nextWord & ~kHelNextPresent;
			_sqProgress = 0;
		}

		// Write the element to the SQ chunk.
		auto ptr = reinterpret_cast<char *>(_sqChunks[_sqCurrentChunk - 2]) +
		           sizeof(HelChunk) + _sqProgress;
		auto element = reinterpret_cast<HelElement *>(ptr);
		element->length = dataLength;
		element->opcode = opcode;
		element->context = reinterpret_cast<void *>(context);

		// Copy each segment.
		size_t offset = 0;
		for (size_t i = 0; i < numSegments; ++i) {
			memcpy(ptr + sizeof(HelElement) + offset, segments[i], segmentSizes[i]);
			offset += segmentSizes[i];
		}

		_sqProgress += elementSize;

		// Update the progress futex.
		__atomic_store_n(&_sqChunks[_sqCurrentChunk - 2]->progressFutex, _sqProgress, __ATOMIC_RELEASE);

		// Signal the kernel.
		auto futex = __atomic_fetch_or(&_queue->kernelNotify, kHelKernelNotifySqProgress, __ATOMIC_RELEASE);
		if (!(futex & kHelKernelNotifySqProgress))
			HEL_CHECK(helDriveQueue(_handle, 0, 0));
	}

	void *dequeueSingle() {
		while (true) {
			bool done;
			_waitProgressFutex(&done);
			if (done) {
				auto cn = _retrieveChunk;
				auto next = __atomic_load_n(&_chunks[cn]->next, __ATOMIC_ACQUIRE);

				// Reset and supply the chunk again.
				_chunks[cn]->next = 0;
				_chunks[cn]->progressFutex = 0;
				__atomic_store_n(&_chunks[_tailChunk]->next, cn | kHelNextPresent, __ATOMIC_RELEASE);
				_tailChunk = cn;
				_wakeHeadFutex();

				_lastProgress = 0;
				// Otherwise, the kernel would not have set the done bit.
				__ensure(next & kHelNextPresent);
				_retrieveChunk = next & ~kHelNextPresent;
				continue;
			}

			// Dequeue the next element.
			auto ptr = (char *)_chunks[_retrieveChunk] + sizeof(HelChunk) + _lastProgress;
			auto element = load<HelElement>(ptr);
			_lastProgress += sizeof(HelElement) + element.length;
			return ptr + sizeof(HelElement);
		}
	}

private:
	void _wakeHeadFutex() {
		auto futex =
		    __atomic_fetch_or(&_queue->kernelNotify, kHelKernelNotifySupplyCqChunks, __ATOMIC_RELEASE);
		if (!(futex & kHelKernelNotifySupplyCqChunks))
			HEL_CHECK(helDriveQueue(_handle, 0, 0));
	}

	void _waitProgressFutex(bool *done) {
		// userNotify bits checked by this function (these MUST be checked in the loop below!).
		const auto relevantNotify = kHelUserNotifyCqProgress;
		// userNotify bits ignored by this function.
		const auto maskedNotify = kHelUserNotifySupplySqChunks;

		// Relaxed is enough here: if a relevant bit in notify is set, we will always go through
		// the load-acquire on the fetch_and() code path and re-check a notification afterwards
		// before we conclude that there is truly nothing pending anymore.
		auto notify = __atomic_load_n(&_queue->userNotify, __ATOMIC_RELAXED);
		while(true) {
			// Note: notify is reloaded at the end of each iteration below.
			_pendingNotify |= notify;

			if (_pendingNotify & kHelUserNotifyCqProgress) {
				auto progress = __atomic_load_n(&_chunks[_retrieveChunk]->progressFutex, __ATOMIC_ACQUIRE);
				__ensure(!(progress & ~(kHelProgressMask | kHelProgressFull | kHelProgressDone)));
				if (progress & kHelProgressFull)
					__ensure(_retrieveChunk != _tailChunk);
				if (_lastProgress != (progress & kHelProgressMask)) {
					*done = false;
					return;
				} else if (progress & kHelProgressDone) {
					__ensure(progress & kHelProgressFull);
					*done = true;
					return;
				}
			}

			// If we get here, no relevant notifications are pending.
			// Clear all relevant bits or wait in the kernel if all of them are already clear.
			auto notifyToClear = notify & relevantNotify;
			_pendingNotify &= ~relevantNotify;
			if (!notifyToClear) {
				__ensure(!(_pendingNotify & ~maskedNotify));

				auto e = helDriveQueue(_handle, kHelDriveWait, maskedNotify);
				if (e != kHelErrCancelled)
					HEL_CHECK(e);
				// Relaxed is enough (same reasoning as for the initial load).
				notify = __atomic_load_n(&_queue->userNotify, __ATOMIC_RELAXED);
			} else {
				// Note that we will check all cleared notifications again in the next iteration.
				// This RMW happens before the next progressFutex wait due to the load-acquire here.
				notify = __atomic_fetch_and(&_queue->userNotify, ~notifyToClear, __ATOMIC_ACQUIRE);
			}
		}
	}

private:
	HelHandle _handle;
	HelQueue *_queue;
	HelChunk *_chunks[2];
	HelChunk *_sqChunks[2];
	int _retrieveChunk;
	int _tailChunk;
	int _lastProgress;
	int _pendingNotify;
	// SQ state.
	int _sqCurrentChunk;
	int _sqProgress;
	size_t _chunkSize;
};

frg::manual_box<Queue> globalQueue;

extern "C" void __mlibc_sysdep_rtld_postfork() {
	if(globalQueue.valid())
		globalQueue.destruct();
	fileTable = nullptr;
}

HelSimpleResult *parseSimple(void *&element) {
	auto result = reinterpret_cast<HelSimpleResult *>(element);
	element = (char *)element + sizeof(HelSimpleResult);
	return result;
}

HelInlineResult *parseInline(void *&element) {
	auto result = reinterpret_cast<HelInlineResult *>(element);
	element = (char *)element + sizeof(HelInlineResult) + ((result->length + 7) & ~size_t(7));
	return result;
}

HelLengthResult *parseLength(void *&element) {
	auto result = reinterpret_cast<HelLengthResult *>(element);
	element = (char *)element + sizeof(HelLengthResult);
	return result;
}

HelHandleResult *parseHandle(void *&element) {
	auto result = reinterpret_cast<HelHandleResult *>(element);
	element = (char *)element + sizeof(HelHandleResult);
	return result;
}

namespace mlibc {

int Sysdeps<TpSet>::operator()(void *pointer) {
#if defined(__x86_64__)
	HEL_CHECK(helWriteFsBase(pointer));
#elif defined(__aarch64__)
	asm volatile("msr tpidr_el0, %0" ::"r"(pointer));
#elif defined(__riscv) && __riscv_xlen == 64
	asm volatile("mv tp, %0" : : "r"(pointer) : "memory");
#else
#error Unknown architecture
#endif
	return 0;
}

int Sysdeps<Open>::operator()(const char *path, int flags, mode_t mode, int *fd) {
	uint32_t proto_flags = 0;
	if ((flags & O_ACCMODE) == O_RDONLY)
		proto_flags |= managarm::posix::OpenFlags::OF_RDONLY;
	else if ((flags & O_ACCMODE) == O_WRONLY)
		proto_flags |= managarm::posix::OpenFlags::OF_WRONLY;
	else if ((flags & O_ACCMODE) == O_RDWR)
		proto_flags |= managarm::posix::OpenFlags::OF_RDWR;

	cacheFileTable();
	HelAction actions[4];

	managarm::posix::OpenAtRequest<LdsoAllocator> req(getLdsoAllocator());
	req.set_fd(AT_FDCWD);
	req.set_flags(proto_flags);
	req.set_mode(mode);
	req.set_path(frg::string<LdsoAllocator>(getLdsoAllocator(), path));

	if (!globalQueue.valid())
		globalQueue.initialize();

	frg::string<LdsoAllocator> head(getLdsoAllocator());
	frg::string<LdsoAllocator> tail(getLdsoAllocator());
	head.resize(req.size_of_head());
	tail.resize(req.size_of_tail());
	bragi::limited_writer headWriter{head.data(), head.size()};
	bragi::limited_writer tailWriter{tail.data(), tail.size()};
	auto headOk = req.encode_head(headWriter);
	auto tailOk = req.encode_tail(tailWriter);
	__ensure(headOk);
	__ensure(tailOk);

	actions[0].type = kHelActionOffer;
	actions[0].flags = kHelItemAncillary;
	actions[1].type = kHelActionSendFromBuffer;
	actions[1].flags = kHelItemChain;
	actions[1].buffer = head.data();
	actions[1].length = head.size();
	actions[2].type = kHelActionSendFromBuffer;
	actions[2].flags = kHelItemChain;
	actions[2].buffer = tail.data();
	actions[2].length = tail.size();
	actions[3].type = kHelActionRecvInline;
	actions[3].flags = 0;

	HelSqExchangeMsgs sqHeader;
	sqHeader.lane = posixLane;
	sqHeader.count = 4;
	sqHeader.flags = 0;
	const void *segments[] = {&sqHeader, actions};
	size_t segmentSizes[] = {sizeof(sqHeader), 4 * sizeof(HelAction)};
	globalQueue->pushSq(kHelSubmitExchangeMsgs, 0, segments, segmentSizes, 2);

	auto element = globalQueue->dequeueSingle();
	auto offer = parseHandle(element);
	auto send_head = parseSimple(element);
	auto send_tail = parseSimple(element);
	auto recv_resp = parseInline(element);
	HEL_CHECK(offer->error);
	HEL_CHECK(send_head->error);
	HEL_CHECK(send_tail->error);
	HEL_CHECK(recv_resp->error);

	managarm::posix::OpenAtResponse<LdsoAllocator> resp(getLdsoAllocator());
	resp.ParseFromArray(recv_resp->data, recv_resp->length);

	if (resp.error() == managarm::posix::Errors::FILE_NOT_FOUND)
		return -1;
	__ensure(resp.error() == managarm::posix::Errors::SUCCESS);
	*fd = resp.fd();
	return 0;
}

int Sysdeps<Stat>::operator()(
    fsfd_target fsfdt, int fd, const char *path, int flags, struct stat *result
) {
	cacheFileTable();
	HelAction actions[4];

	managarm::posix::FstatAtRequest<LdsoAllocator> req(getLdsoAllocator());
	if (fsfdt == fsfd_target::path) {
		req.set_fd(AT_FDCWD);
		req.set_path(frg::string<LdsoAllocator>(getLdsoAllocator(), path));
	} else if (fsfdt == fsfd_target::fd) {
		flags |= AT_EMPTY_PATH;
		req.set_fd(fd);
	} else {
		__ensure(fsfdt == fsfd_target::fd_path);
		req.set_fd(fd);
		req.set_path(frg::string<LdsoAllocator>(getLdsoAllocator(), path));
	}

	if (!(flags & AT_EMPTY_PATH) && (!path || !strlen(path)))
		return ENOENT;

	req.set_flags(flags);

	if (!globalQueue.valid())
		globalQueue.initialize();

	frg::string<LdsoAllocator> head(getLdsoAllocator());
	frg::string<LdsoAllocator> tail(getLdsoAllocator());
	head.resize(req.size_of_head());
	tail.resize(req.size_of_tail());
	bragi::limited_writer headWriter{head.data(), head.size()};
	bragi::limited_writer tailWriter{tail.data(), tail.size()};
	auto headOk = req.encode_head(headWriter);
	auto tailOk = req.encode_tail(tailWriter);
	__ensure(headOk);
	__ensure(tailOk);

	actions[0].type = kHelActionOffer;
	actions[0].flags = kHelItemAncillary;
	actions[1].type = kHelActionSendFromBuffer;
	actions[1].flags = kHelItemChain;
	actions[1].buffer = head.data();
	actions[1].length = head.size();
	actions[2].type = kHelActionSendFromBuffer;
	actions[2].flags = kHelItemChain;
	actions[2].buffer = tail.data();
	actions[2].length = tail.size();
	actions[3].type = kHelActionRecvInline;
	actions[3].flags = 0;

	HelSqExchangeMsgs sqHeader;
	sqHeader.lane = posixLane;
	sqHeader.count = 4;
	sqHeader.flags = 0;
	const void *segments[] = {&sqHeader, actions};
	size_t segmentSizes[] = {sizeof(sqHeader), 4 * sizeof(HelAction)};
	globalQueue->pushSq(kHelSubmitExchangeMsgs, 0, segments, segmentSizes, 2);

	auto element = globalQueue->dequeueSingle();
	auto offer = parseHandle(element);
	auto send_head = parseSimple(element);
	auto send_tail = parseSimple(element);
	auto recv_resp = parseInline(element);
	HEL_CHECK(offer->error);
	HEL_CHECK(send_head->error);
	HEL_CHECK(send_tail->error);
	HEL_CHECK(recv_resp->error);

	managarm::posix::FstatAtResponse<LdsoAllocator> resp(getLdsoAllocator());
	resp.ParseFromArray(recv_resp->data, recv_resp->length);

	if (resp.error() == managarm::posix::Errors::FILE_NOT_FOUND)
		return ENOENT;
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return EIO;

	memset(result, 0, sizeof(struct stat));

	switch (resp.file_type()) {
		case managarm::posix::FileType::FT_REGULAR:
			result->st_mode = S_IFREG;
			break;
		case managarm::posix::FileType::FT_DIRECTORY:
			result->st_mode = S_IFDIR;
			break;
		case managarm::posix::FileType::FT_SYMLINK:
			result->st_mode = S_IFLNK;
			break;
		case managarm::posix::FileType::FT_CHAR_DEVICE:
			result->st_mode = S_IFCHR;
			break;
		case managarm::posix::FileType::FT_BLOCK_DEVICE:
			result->st_mode = S_IFBLK;
			break;
		case managarm::posix::FileType::FT_SOCKET:
			result->st_mode = S_IFSOCK;
			break;
		case managarm::posix::FileType::FT_FIFO:
			result->st_mode = S_IFIFO;
			break;
		default:
			__ensure(!resp.file_type());
	}

	result->st_dev = resp.stat_dev();
	result->st_ino = resp.fs_inode();
	result->st_mode |= resp.mode();
	result->st_nlink = resp.num_links();
	result->st_uid = resp.uid();
	result->st_gid = resp.gid();
	result->st_rdev = resp.ref_devnum();
	result->st_size = resp.file_size();
	result->st_atim.tv_sec = resp.atime_secs();
	result->st_atim.tv_nsec = resp.atime_nanos();
	result->st_mtim.tv_sec = resp.mtime_secs();
	result->st_mtim.tv_nsec = resp.mtime_nanos();
	result->st_ctim.tv_sec = resp.ctime_secs();
	result->st_ctim.tv_nsec = resp.ctime_nanos();
	result->st_blksize = 4096;
	result->st_blocks = resp.file_size() / 512 + 1;
	return 0;
}

int Sysdeps<Seek>::operator()(int fd, off_t offset, int whence, off_t *new_offset) {
	__ensure(whence == SEEK_SET);

	cacheFileTable();
	auto lane = __atomic_load_n(&fileTable[fd].handle, __ATOMIC_RELAXED);
	HelAction actions[3];

	managarm::fs::CntRequest<LdsoAllocator> req(getLdsoAllocator());
	req.set_req_type(managarm::fs::CntReqType::SEEK_ABS);
	req.set_rel_offset(offset);

	if (!globalQueue.valid())
		globalQueue.initialize();

	frg::string<LdsoAllocator> ser(getLdsoAllocator());
	req.SerializeToString(&ser);
	actions[0].type = kHelActionOffer;
	actions[0].flags = kHelItemAncillary;
	actions[1].type = kHelActionSendFromBuffer;
	actions[1].flags = kHelItemChain;
	actions[1].buffer = ser.data();
	actions[1].length = ser.size();
	actions[2].type = kHelActionRecvInline;
	actions[2].flags = 0;

	HelSqExchangeMsgs sqHeader;
	sqHeader.lane = lane;
	sqHeader.count = 3;
	sqHeader.flags = 0;
	const void *segments[] = {&sqHeader, actions};
	size_t segmentSizes[] = {sizeof(sqHeader), 3 * sizeof(HelAction)};
	globalQueue->pushSq(kHelSubmitExchangeMsgs, 0, segments, segmentSizes, 2);

	auto element = globalQueue->dequeueSingle();
	auto offer = parseHandle(element);
	auto send_req = parseSimple(element);
	auto recv_resp = parseInline(element);
	HEL_CHECK(offer->error);
	HEL_CHECK(send_req->error);
	HEL_CHECK(recv_resp->error);

	managarm::fs::SvrResponse<LdsoAllocator> resp(getLdsoAllocator());
	resp.ParseFromArray(recv_resp->data, recv_resp->length);
	__ensure(resp.error() == managarm::fs::Errors::SUCCESS);
	*new_offset = offset;
	return 0;
}

int Sysdeps<Read>::operator()(int fd, void *data, size_t length, ssize_t *bytes_read) {
	cacheFileTable();
	auto lane = __atomic_load_n(&fileTable[fd].handle, __ATOMIC_RELAXED);
	HelAction actions[5];

	managarm::fs::ReadRequest<LdsoAllocator> req(getLdsoAllocator());
	req.set_size(length);

	if (!globalQueue.valid())
		globalQueue.initialize();

	frg::string<LdsoAllocator> ser(getLdsoAllocator());
	req.SerializeToString(&ser);
	actions[0].type = kHelActionOffer;
	actions[0].flags = kHelItemAncillary;
	actions[1].type = kHelActionSendFromBuffer;
	actions[1].flags = kHelItemChain;
	actions[1].buffer = ser.data();
	actions[1].length = ser.size();
	actions[2].type = kHelActionImbueCredentials;
	actions[2].handle = kHelThisThread;
	actions[2].flags = kHelItemChain;
	actions[3].type = kHelActionRecvInline;
	actions[3].flags = kHelItemChain;
	actions[4].type = kHelActionRecvToBuffer;
	actions[4].flags = 0;
	actions[4].buffer = data;
	actions[4].length = length;

	HelSqExchangeMsgs sqHeader;
	sqHeader.lane = lane;
	sqHeader.count = 5;
	sqHeader.flags = 0;
	const void *segments[] = {&sqHeader, actions};
	size_t segmentSizes[] = {sizeof(sqHeader), 5 * sizeof(HelAction)};
	globalQueue->pushSq(kHelSubmitExchangeMsgs, 0, segments, segmentSizes, 2);

	auto element = globalQueue->dequeueSingle();
	auto offer = parseHandle(element);
	auto send_req = parseSimple(element);
	auto imbue_creds = parseSimple(element);
	auto recv_resp = parseInline(element);
	auto recv_data = parseLength(element);
	HEL_CHECK(offer->error);
	HEL_CHECK(send_req->error);
	HEL_CHECK(imbue_creds->error);
	HEL_CHECK(recv_resp->error);
	HEL_CHECK(recv_data->error);

	managarm::fs::SvrResponse<LdsoAllocator> resp(getLdsoAllocator());
	resp.ParseFromArray(recv_resp->data, recv_resp->length);
	__ensure(resp.error() == managarm::fs::Errors::SUCCESS);
	*bytes_read = recv_data->length;
	return 0;
}

int Sysdeps<VmMap>::operator()(void *hint, size_t size, int prot, int flags, int fd, off_t offset, void **window) {
	cacheFileTable();
	HelAction actions[3];

	managarm::posix::VmMapRequest<LdsoAllocator> req(getLdsoAllocator());
	req.set_address_hint(reinterpret_cast<uintptr_t>(hint));
	req.set_size(size);
	req.set_mode(prot);
	req.set_flags(flags);
	req.set_fd(fd);
	req.set_rel_offset(offset);

	if (!globalQueue.valid())
		globalQueue.initialize();

	frg::string<LdsoAllocator> ser(getLdsoAllocator());
	req.SerializeToString(&ser);
	actions[0].type = kHelActionOffer;
	actions[0].flags = kHelItemAncillary;
	actions[1].type = kHelActionSendFromBuffer;
	actions[1].flags = kHelItemChain;
	actions[1].buffer = ser.data();
	actions[1].length = ser.size();
	actions[2].type = kHelActionRecvInline;
	actions[2].flags = 0;

	HelSqExchangeMsgs sqHeader;
	sqHeader.lane = posixLane;
	sqHeader.count = 3;
	sqHeader.flags = 0;
	const void *segments[] = {&sqHeader, actions};
	size_t segmentSizes[] = {sizeof(sqHeader), 3 * sizeof(HelAction)};
	globalQueue->pushSq(kHelSubmitExchangeMsgs, 0, segments, segmentSizes, 2);

	auto element = globalQueue->dequeueSingle();
	auto offer = parseHandle(element);
	auto send_req = parseSimple(element);
	auto recv_resp = parseInline(element);

	HEL_CHECK(offer->error);
	HEL_CHECK(send_req->error);
	HEL_CHECK(recv_resp->error);

	managarm::posix::VmMapResponse<LdsoAllocator> resp(getLdsoAllocator());
	resp.ParseFromArray(recv_resp->data, recv_resp->length);
	__ensure(resp.error() == managarm::posix::Errors::SUCCESS);
	*window = reinterpret_cast<void *>(resp.offset());
	return 0;
}

int Sysdeps<Close>::operator()(int fd) {
	cacheFileTable();
	HelAction actions[3];

	managarm::posix::CloseRequest<LdsoAllocator> req(getLdsoAllocator());
	req.set_fd(fd);

	if (!globalQueue.valid())
		globalQueue.initialize();

	frg::string<LdsoAllocator> ser(getLdsoAllocator());
	req.SerializeToString(&ser);
	actions[0].type = kHelActionOffer;
	actions[0].flags = kHelItemAncillary;
	actions[1].type = kHelActionSendFromBuffer;
	actions[1].flags = kHelItemChain;
	actions[1].buffer = ser.data();
	actions[1].length = ser.size();
	actions[2].type = kHelActionRecvInline;
	actions[2].flags = 0;
	HelSqExchangeMsgs sqHeader;
	sqHeader.lane = posixLane;
	sqHeader.count = 3;
	sqHeader.flags = 0;
	const void *segments[] = {&sqHeader, actions};
	size_t segmentSizes[] = {sizeof(sqHeader), 3 * sizeof(HelAction)};
	globalQueue->pushSq(kHelSubmitExchangeMsgs, 0, segments, segmentSizes, 2);

	auto element = globalQueue->dequeueSingle();
	auto offer = parseHandle(element);
	auto send_req = parseSimple(element);
	auto recv_resp = parseInline(element);
	HEL_CHECK(offer->error);
	HEL_CHECK(send_req->error);
	HEL_CHECK(recv_resp->error);

	managarm::posix::CloseResponse<LdsoAllocator> resp(getLdsoAllocator());
	resp.ParseFromArray(recv_resp->data, recv_resp->length);
	__ensure(resp.error() == managarm::posix::Errors::SUCCESS);
	return 0;
}

pid_t Sysdeps<FutexTid>::operator()() {
	HelWord tid = 0;
	HEL_CHECK(helSyscall0_1(kHelCallSuper + posix::superGetTid, &tid));

	return tid;
}

int Sysdeps<FutexWait>::operator()(int *pointer, int expected, const struct timespec *time) {
	// This implementation is inherently signal-safe.
	int err = 0;

	if (time) {
		uint64_t tick;
		HEL_CHECK(helGetClock(&tick));

		err = helFutexWait(pointer, expected, tick + time->tv_nsec + time->tv_sec * 1000000000);
	} else {
		err = helFutexWait(pointer, expected, -1);
	}

	switch (err) {
		case kHelErrNone: return 0;
		case kHelErrTimeout: return ETIMEDOUT;
		case kHelErrCancelled: return EINTR;
		case kHelErrIllegalArgs: return EINVAL;
		case kHelErrFutexRace: return EAGAIN;
		default: {
			mlibc::infoLogger() << "mlibc: helFutexWait returned unexpected error "
								<< err << frg::endlog;
			return EINVAL;
		}
	}
}

int Sysdeps<FutexWake>::operator()(int *pointer, bool all) {
	// This implementation is inherently signal-safe.
	if (helFutexWake(pointer, all ? UINT32_MAX : 1))
		return -1;
	return 0;
}

int Sysdeps<VmProtect>::operator()(void *pointer, size_t size, int prot) {
	managarm::posix::VmProtectRequest<LdsoAllocator> req(getLdsoAllocator());
	req.set_address(reinterpret_cast<uintptr_t>(pointer));
	req.set_size(size);
	req.set_mode(prot);

	if (!globalQueue.valid())
		globalQueue.initialize();

	frg::string<LdsoAllocator> ser(getLdsoAllocator());
	req.SerializeToString(&ser);

	HelAction actions[3];
	actions[0].type = kHelActionOffer;
	actions[0].flags = kHelItemAncillary;
	actions[1].type = kHelActionSendFromBuffer;
	actions[1].flags = kHelItemChain;
	actions[1].buffer = ser.data();
	actions[1].length = ser.size();
	actions[2].type = kHelActionRecvInline;
	actions[2].flags = 0;
	HelSqExchangeMsgs sqHeader;
	sqHeader.lane = posixLane;
	sqHeader.count = 3;
	sqHeader.flags = 0;
	const void *segments[] = {&sqHeader, actions};
	size_t segmentSizes[] = {sizeof(sqHeader), 3 * sizeof(HelAction)};
	globalQueue->pushSq(kHelSubmitExchangeMsgs, 0, segments, segmentSizes, 2);

	auto element = globalQueue->dequeueSingle();
	auto offer = parseHandle(element);
	auto send_req = parseSimple(element);
	auto recv_resp = parseInline(element);
	HEL_CHECK(offer->error);
	HEL_CHECK(send_req->error);
	HEL_CHECK(recv_resp->error);

	managarm::posix::VmProtectResponse<LdsoAllocator> resp(getLdsoAllocator());
	resp.ParseFromArray(recv_resp->data, recv_resp->length);
	__ensure(resp.error() == managarm::posix::Errors::SUCCESS);
	return 0;
}

} // namespace mlibc
