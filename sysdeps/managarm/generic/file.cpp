
#include <asm/ioctls.h>
#include <dirent.h>
#include <errno.h>
#include <frg/small_vector.hpp>
#include <frg/vector.hpp>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/signalfd.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include <bits/ensure.h>
#include <bits/errors.hpp>
#include <bragi/helpers-frigg.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/posix-pipe.hpp>
#include <protocols/posix/supercalls.hpp>

#include <fs.frigg_bragi.hpp>
#include <posix.frigg_bragi.hpp>

HelHandle __mlibc_getPassthrough(int fd) {
	auto handle = getHandleForFd(fd);
	__ensure(handle);
	return handle;
}

namespace mlibc {

namespace {

inline int doSynchronize(int fd, managarm::posix::SynchronizeScope scope,
		uint32_t flags) {
	SignalGuard sguard;

	managarm::posix::SynchronizeRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_scope(scope);
	req.set_flags(flags);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
		getPosixLane(),
		helix_ng::offer(
			helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			helix_ng::recvInline()
		)
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::SynchronizeResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	return resp.error() | toErrno;
}

} // namespace

int Sysdeps<Chdir>::operator()(const char *path) {
	SignalGuard sguard;

	managarm::posix::ChdirRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));

	auto [offer, send_req, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::ChdirResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Fchdir>::operator()(int fd) {
	SignalGuard sguard;

	managarm::posix::FchdirRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FchdirResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	return 0;
}

int Sysdeps<Chroot>::operator()(const char *path) {
	SignalGuard sguard;

	managarm::posix::ChrootRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));

	auto [offer, send_req, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::ChrootResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	return 0;
}

int Sysdeps<Mkdir>::operator()(const char *path, mode_t mode) { return sysdep<Mkdirat>(AT_FDCWD, path, mode); }

int Sysdeps<Mkdirat>::operator()(int dirfd, const char *path, mode_t mode) {
	SignalGuard sguard;

	managarm::posix::MkdirAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(dirfd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	req.set_mode(mode);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::MkdirAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Symlink>::operator()(const char *target_path, const char *link_path) {
	return sysdep<Symlinkat>(target_path, AT_FDCWD, link_path);
}

int Sysdeps<Symlinkat>::operator()(const char *target_path, int dirfd, const char *link_path) {
	SignalGuard sguard;

	managarm::posix::SymlinkAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(dirfd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), link_path));
	req.set_target_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), target_path));

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::SymlinkAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Link>::operator()(const char *old_path, const char *new_path) {
	return sysdep<Linkat>(AT_FDCWD, old_path, AT_FDCWD, new_path, 0);
}

int Sysdeps<Linkat>::operator()(int olddirfd, const char *old_path, int newdirfd, const char *new_path, int flags) {
	SignalGuard sguard;

	managarm::posix::LinkAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), old_path));
	req.set_target_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), new_path));
	req.set_fd(olddirfd);
	req.set_newfd(newdirfd);
	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::LinkAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Rename>::operator()(const char *path, const char *new_path) {
	return sysdep<Renameat>(AT_FDCWD, path, AT_FDCWD, new_path);
}

int Sysdeps<Renameat>::operator()(int olddirfd, const char *old_path, int newdirfd, const char *new_path) {
	return sysdep<Renameat2>(olddirfd, old_path, newdirfd, new_path, 0);
}

int Sysdeps<Renameat2>::operator()(
		int olddirfd, const char *old_path, int newdirfd, const char *new_path, unsigned int flags) {
	SignalGuard sguard;

	managarm::posix::RenameAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), old_path));
	req.set_target_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), new_path));
	req.set_fd(olddirfd);
	req.set_newfd(newdirfd);
	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::RenameAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<FdToPath>::operator()(int fd, char **out) {
	frg::string path{getAllocator()};
	frg::output_to(path) << frg::fmt("/proc/self/fd/{}", fd);
	*out = path.data();
	path.detach();
	return 0;
}

namespace {

int do_dup2(int fd, int flags, int newfd, bool fcntl_mode, int *outfd) {
	SignalGuard sguard;

	managarm::posix::Dup2Request<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_newfd(newfd);
	req.set_flags(flags);
	req.set_fcntl_mode(fcntl_mode);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::Dup2Response resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	if (outfd)
		*outfd = resp.fd();

	return 0;
}

int getRecordLock(int fd, managarm::posix::LockOwner owner, struct flock *lock) {
	SignalGuard sguard;
	if (owner == managarm::posix::LockOwner::FILE_DESCRIPTION && lock->l_pid)
		return EINVAL;

	managarm::posix::FdGetLockRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_type(lock->l_type);
	req.set_whence(lock->l_whence);
	req.set_start(lock->l_start);
	req.set_length(lock->l_len);
	req.set_owner(owner);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FdGetLockResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	lock->l_type = resp.type();
	if (resp.type() != F_UNLCK) {
		lock->l_whence = SEEK_SET;
		lock->l_start = resp.start();
		lock->l_len = resp.length();
		lock->l_pid = resp.pid();
	}
	return 0;
}

int setRecordLock(int fd, managarm::posix::LockOwner owner, const struct flock *lock, bool wait) {
	SignalGuard sguard;
	if (owner == managarm::posix::LockOwner::FILE_DESCRIPTION && lock->l_pid)
		return EINVAL;
	if (wait)
		mlibc::thread_testcancel();

	managarm::posix::FdSetLockRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_type(lock->l_type);
	req.set_whence(lock->l_whence);
	req.set_start(lock->l_start);
	req.set_length(lock->l_len);
	req.set_owner(owner);
	req.set_wait(wait);
	req.set_cancellation_id(allocateCancellationId());

	auto [offer, send_req, recv_resp] = exchangeMsgsSyncCancellable(
	    getPosixLane(),
	    req.cancellation_id(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FdSetLockResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	return resp.error() | toErrno;
}

} // namespace

int Sysdeps<Fcntl>::operator()(int fd, int request, va_list args, int *result) {
	SignalGuard sguard;
	*result = 0;
	if (request == F_DUPFD) {
		int newfd;
		int wantedFd = va_arg(args, int);
		if (int e = do_dup2(fd, 0, wantedFd, true, &newfd); e)
			return e;
		*result = newfd;
		return 0;
	} else if (request == F_DUPFD_CLOEXEC) {
		int newfd;
		int wantedFd = va_arg(args, int);
		if (int e = do_dup2(fd, O_CLOEXEC, wantedFd, true, &newfd); e)
			return e;
		*result = newfd;
		return 0;
	} else if (request == F_DUPFD_QUERY) {
		int query_fd = va_arg(args, int);
		managarm::posix::DupFdQueryRequest<SysdepsAllocator> req(getSysdepsAllocator());
		req.set_fd(fd);
		req.set_query_fd(query_fd);

		auto [offer, send_req, recv_resp] = exchangeMsgsSync(
		    getPosixLane(),
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
		    )
		);
		HEL_CHECK(offer.error());
		HEL_CHECK(send_req.error());
		HEL_CHECK(recv_resp.error());

		managarm::posix::DupFdQueryResponse<SysdepsAllocator> resp(getSysdepsAllocator());
		resp.ParseFromArray(recv_resp.data(), recv_resp.length());
		if (resp.error() != managarm::posix::Errors::SUCCESS)
			return resp.error() | toErrno;
		*result = resp.result();
		return 0;
	} else if (request == F_GETFD) {
		managarm::posix::FdGetFlagsRequest<SysdepsAllocator> req(getSysdepsAllocator());
		req.set_fd(fd);

		auto [offer, send_req, recv_resp] = exchangeMsgsSync(
		    getPosixLane(),
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
		    )
		);
		HEL_CHECK(offer.error());
		HEL_CHECK(send_req.error());
		HEL_CHECK(recv_resp.error());

		managarm::posix::FdGetFlagsResponse<SysdepsAllocator> resp(getSysdepsAllocator());
		resp.ParseFromArray(recv_resp.data(), recv_resp.length());
		if (resp.error() != managarm::posix::Errors::SUCCESS)
			return resp.error() | toErrno;
		*result = resp.flags();
		return 0;
	} else if (request == F_SETFD) {
		managarm::posix::FdSetFlagsRequest<SysdepsAllocator> req(getSysdepsAllocator());
		req.set_fd(fd);
		req.set_flags(va_arg(args, int));

		auto [offer, send_req, recv_resp] = exchangeMsgsSync(
		    getPosixLane(),
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
		    )
		);
		HEL_CHECK(offer.error());
		HEL_CHECK(send_req.error());
		HEL_CHECK(recv_resp.error());

		managarm::posix::FdSetFlagsResponse<SysdepsAllocator> resp(getSysdepsAllocator());
		resp.ParseFromArray(recv_resp.data(), recv_resp.length());
		if (resp.error() != managarm::posix::Errors::SUCCESS)
			return resp.error() | toErrno;
		*result = static_cast<int>(resp.error());
		return 0;
	} else if (request == F_GETFL) {
		auto handle = getHandleForFd(fd);
		if (!handle)
			return EBADF;

		managarm::fs::CntRequest<SysdepsAllocator> req(getSysdepsAllocator());
		req.set_req_type(managarm::fs::CntReqType::PT_GET_FILE_FLAGS);
		req.set_fd(fd);

		auto [offer, send_req, recv_resp] = exchangeMsgsSync(
		    handle,
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
		    )
		);
		HEL_CHECK(offer.error());
		HEL_CHECK(send_req.error());
		HEL_CHECK(recv_resp.error());

		managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
		resp.ParseFromArray(recv_resp.data(), recv_resp.length());
		if (resp.error() == managarm::fs::Errors::ILLEGAL_OPERATION_TARGET) {
			mlibc::infoLogger() << "\e[31mmlibc: fcntl(F_GETFL) unimplemented for this file\e[39m"
			                    << frg::endlog;
			return EINVAL;
		} else if (resp.error() != managarm::fs::Errors::SUCCESS) {
			return resp.error() | toErrno;
		}

		*result = resp.flags();
		return 0;
	} else if (request == F_SETFL) {
		auto handle = getHandleForFd(fd);
		if (!handle)
			return EBADF;

		managarm::fs::CntRequest<SysdepsAllocator> req(getSysdepsAllocator());
		req.set_req_type(managarm::fs::CntReqType::PT_SET_FILE_FLAGS);
		req.set_fd(fd);
		req.set_flags(va_arg(args, int));

		auto [offer, send_req, recv_resp] = exchangeMsgsSync(
		    handle,
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
		    )
		);
		HEL_CHECK(offer.error());
		HEL_CHECK(send_req.error());
		HEL_CHECK(recv_resp.error());

		managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
		resp.ParseFromArray(recv_resp.data(), recv_resp.length());
		if (resp.error() == managarm::fs::Errors::ILLEGAL_OPERATION_TARGET) {
			mlibc::infoLogger() << "\e[31mmlibc: fcntl(F_SETFL) unimplemented for this file\e[39m"
			                    << frg::endlog;
			return EINVAL;
		} else if (resp.error() != managarm::fs::Errors::SUCCESS) {
			return resp.error() | toErrno;
		}

		*result = 0;
		return 0;
	} else if (request == F_SETLK || request == F_SETLKW) {
		return setRecordLock(
		    fd,
		    managarm::posix::LockOwner::FILE_TABLE,
		    va_arg(args, struct flock *),
		    request == F_SETLKW
		);
	} else if (request == F_GETLK) {
		return getRecordLock(
		    fd, managarm::posix::LockOwner::FILE_TABLE, va_arg(args, struct flock *)
		);
	} else if (request == F_OFD_SETLK || request == F_OFD_SETLKW) {
		return setRecordLock(
		    fd,
		    managarm::posix::LockOwner::FILE_DESCRIPTION,
		    va_arg(args, struct flock *),
		    request == F_OFD_SETLKW
		);
	} else if (request == F_OFD_GETLK) {
		return getRecordLock(
		    fd, managarm::posix::LockOwner::FILE_DESCRIPTION, va_arg(args, struct flock *)
		);
	} else if (request == F_ADD_SEALS) {
		auto seals = va_arg(args, int);
		auto handle = getHandleForFd(fd);
		if (!handle)
			return EBADF;

		managarm::fs::CntRequest<SysdepsAllocator> req(getSysdepsAllocator());
		req.set_req_type(managarm::fs::CntReqType::PT_ADD_SEALS);
		req.set_fd(fd);
		req.set_seals(seals);

		auto [offer, send_req, recv_resp] = exchangeMsgsSync(
		    handle,
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::RecvInline()
		    )
		);

		HEL_CHECK(offer.error());
		HEL_CHECK(send_req.error());
		HEL_CHECK(recv_resp.error());

		managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
		resp.ParseFromArray(recv_resp.data(), recv_resp.length());
		if (resp.error() == managarm::fs::Errors::ILLEGAL_OPERATION_TARGET) {
			mlibc::infoLogger(
			) << "\e[31mmlibc: fcntl(F_ADD_SEALS) unimplemented for this file\e[39m"
			  << frg::endlog;
			return EINVAL;
		} else if (resp.error() != managarm::fs::Errors::SUCCESS) {
			return resp.error() | toErrno;
		}

		*result = resp.seals();
		return 0;
	} else if (request == F_GET_SEALS) {
		auto handle = getHandleForFd(fd);
		if (!handle)
			return EBADF;

		managarm::fs::CntRequest<SysdepsAllocator> req(getSysdepsAllocator());
		req.set_req_type(managarm::fs::CntReqType::PT_GET_SEALS);
		req.set_fd(fd);

		auto [offer, send_req, recv_resp] = exchangeMsgsSync(
		    handle,
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::RecvInline()
		    )
		);

		HEL_CHECK(offer.error());
		HEL_CHECK(send_req.error());
		HEL_CHECK(recv_resp.error());

		managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
		resp.ParseFromArray(recv_resp.data(), recv_resp.length());
		if (resp.error() == managarm::fs::Errors::ILLEGAL_OPERATION_TARGET) {
			mlibc::infoLogger(
			) << "\e[31mmlibc: fcntl(F_GET_SEALS) unimplemented for this file\e[39m"
			  << frg::endlog;
			return EINVAL;
		} else if (resp.error() != managarm::fs::Errors::SUCCESS) {
			return resp.error() | toErrno;
		}

		*result = resp.seals();
		return 0;
	} else {
		mlibc::infoLogger() << "\e[31mmlibc: Unexpected fcntl() request: " << request << "\e[39m"
		                    << frg::endlog;
		return EINVAL;
	}
}

int Sysdeps<OpenDir>::operator()(const char *path, int *handle) {
	return sysdep<Open>(path, O_DIRECTORY | O_CLOEXEC, 0, handle);
}

int Sysdeps<ReadEntries>::operator()(int fd, void *buffer, size_t max_size, size_t *bytes_read) {
	SignalGuard sguard;
	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::ReadEntriesRequest<SysdepsAllocator> req(getSysdepsAllocator());

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::want_lane,
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	auto conversation = offer.descriptor();
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	auto preamble = bragi::read_preamble(recv_resp);
	__ensure(!preamble.error());

	frg::vector<uint8_t, SysdepsAllocator> tailBuffer{getSysdepsAllocator()};
	tailBuffer.resize(preamble.tail_size());
	auto [recv_tail] = exchangeMsgsSync(
	    conversation.getHandle(), helix_ng::recvBuffer(tailBuffer.data(), tailBuffer.size())
	);

	HEL_CHECK(recv_tail.error());

	auto resp = *bragi::parse_head_tail<managarm::fs::ReadEntriesResponse>(
	    recv_resp, tailBuffer, getSysdepsAllocator()
	);
	recv_resp.reset();

	if (resp.error() == managarm::fs::Errors::END_OF_FILE) {
		*bytes_read = 0;
		return 0;
	} else if (resp.error() != managarm::fs::Errors::SUCCESS) {
		return resp.error() | toErrno;
	}

	__ensure(max_size > sizeof(struct dirent));
	auto ent = new (buffer) struct dirent;
	memset(ent, 0, sizeof(struct dirent));
	memcpy(ent->d_name, resp.path().data(), resp.path().size());
	ent->d_reclen = sizeof(struct dirent);
	ent->d_ino = resp.ino();
	ent->d_off = resp.offset();

	switch (resp.file_type()) {
		case managarm::fs::FileType::DIRECTORY:
			ent->d_type = DT_DIR;
			break;
		case managarm::fs::FileType::REGULAR:
			ent->d_type = DT_REG;
			break;
		case managarm::fs::FileType::SYMLINK:
			ent->d_type = DT_LNK;
			break;
		case managarm::fs::FileType::SOCKET:
			ent->d_type = DT_SOCK;
			break;
		case managarm::fs::FileType::CHAR_DEVICE:
			ent->d_type = DT_CHR;
			break;
		case managarm::fs::FileType::BLOCK_DEVICE:
			ent->d_type = DT_BLK;
			break;
		case managarm::fs::FileType::FIFO:
			ent->d_type = DT_FIFO;
			break;
	}

	*bytes_read = sizeof(struct dirent);
	return 0;
}

int Sysdeps<Ttyname>::operator()(int fd, char *buf, size_t size) {
	SignalGuard sguard;

	managarm::posix::TtyNameRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::want_lane,
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	auto conversation = offer.descriptor();
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	auto preamble = bragi::read_preamble(recv_resp);
	__ensure(!preamble.error());

	frg::vector<std::byte, SysdepsAllocator> tailBuffer{getSysdepsAllocator()};
	tailBuffer.resize(preamble.tail_size());
	auto [recv_tail] = exchangeMsgsSync(
	    conversation.getHandle(), helix_ng::recvBuffer(tailBuffer.data(), tailBuffer.size())
	);

	HEL_CHECK(recv_tail.error());

	auto resp = *bragi::parse_head_tail<managarm::posix::TtyNameResponse>(
	    recv_resp, tailBuffer, getSysdepsAllocator()
	);
	recv_resp.reset();

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	__ensure(size >= resp.path().size() + 1);
	memcpy(buf, resp.path().data(), size);
	buf[resp.path().size()] = '\0';
	return 0;
}

int Sysdeps<Fdatasync>::operator()(int fd) {
	return doSynchronize(fd, managarm::posix::SynchronizeScope::FILE,
		managarm::posix::SynchronizeFlags::DATA_ONLY);
}

int Sysdeps<GetCwd>::operator()(char *buffer, size_t size) {
	SignalGuard sguard;

	managarm::posix::GetCwdRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(size);

	auto [offer, send_req, recv_resp, recv_path] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline(),
	        helix_ng::recvBuffer(buffer, size)
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());
	HEL_CHECK(recv_path.error());

	managarm::posix::GetCwdResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	if (static_cast<size_t>(resp.size()) >= size)
		return ERANGE;
	return 0;
}

int Sysdeps<VmMap>::operator()(void *hint, size_t size, int prot, int flags, int fd, off_t offset, void **window) {
	SignalGuard sguard;

	managarm::posix::VmMapRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_address_hint(reinterpret_cast<uintptr_t>(hint));
	req.set_size(size);
	req.set_mode(prot);
	req.set_flags(flags);
	req.set_fd(fd);
	req.set_rel_offset(offset);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::VmMapResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*window = reinterpret_cast<void *>(resp.offset());
	return 0;
}

int Sysdeps<VmRemap>::operator()(void *pointer, size_t size, size_t new_size, int flags, void *, void **window) {
	if (flags != MREMAP_MAYMOVE)
		return EINVAL;

	SignalGuard sguard;

	managarm::posix::VmRemapRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_address(reinterpret_cast<uintptr_t>(pointer));
	req.set_size(size);
	req.set_new_size(new_size);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::VmRemapResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*window = reinterpret_cast<void *>(resp.offset());
	return 0;
}

int Sysdeps<VmProtect>::operator()(void *pointer, size_t size, int prot) {
	SignalGuard sguard;

	managarm::posix::VmProtectRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_address(reinterpret_cast<uintptr_t>(pointer));
	req.set_size(size);
	req.set_mode(prot);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::VmProtectResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<VmUnmap>::operator()(void *pointer, size_t size) {
	SignalGuard sguard;

	managarm::posix::VmUnmapRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_address(reinterpret_cast<uintptr_t>(pointer));
	req.set_size(size);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::VmUnmapResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<SetSid>::operator()(pid_t *sid) {
	SignalGuard sguard;

	managarm::posix::SetSidRequest<SysdepsAllocator> req(getSysdepsAllocator());
	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::SetSidResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS) {
		*sid = -1;
		return resp.error() | toErrno;
	}

	*sid = resp.sid();
	return 0;
}

int Sysdeps<Tcgetattr>::operator()(int fd, struct termios *attr) {
	int result;
	if (int e = sysdep<Ioctl>(fd, TCGETS, attr, &result); e)
		return e;
	return 0;
}

int Sysdeps<Tcsetattr>::operator()(int fd, int when, const struct termios *attr) {
	if (when < TCSANOW || when > TCSAFLUSH)
		return EINVAL;

	if (int e = sysdep<Ioctl>(fd, TCSETS, const_cast<struct termios *>(attr), nullptr); e)
		return e;
	return 0;
}

int Sysdeps<Tcdrain>::operator()(int) {
	mlibc::thread_testcancel();

	mlibc::infoLogger() << "\e[35mmlibc: tcdrain() is a stub\e[39m" << frg::endlog;
	return 0;
}

int Sysdeps<Tcgetwinsize>::operator()(int fd, struct winsize *winsz) {
	int result;
	return sysdep<Ioctl>(fd, TIOCGWINSZ, winsz, &result);
}

int Sysdeps<Tcsetwinsize>::operator()(int fd, const struct winsize *winsz) {
	int result;
	return sysdep<Ioctl>(fd, TIOCSWINSZ, const_cast<struct winsize *>(winsz), &result);
}

int Sysdeps<Socket>::operator()(int domain, int type_and_flags, int proto, int *fd) {
	constexpr int type_mask = int(0xF);
	constexpr int flags_mask = ~int(0xF);

	SignalGuard sguard;

	managarm::posix::SocketRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_domain(domain);
	req.set_socktype(type_and_flags & type_mask);
	req.set_protocol(proto);
	req.set_flags(type_and_flags & flags_mask);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::SocketResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*fd = resp.fd();
	return 0;
}

int Sysdeps<Pipe>::operator()(int *fds, int flags) {
	SignalGuard sguard;

	managarm::posix::PipeCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_flags(flags);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::PipeCreateResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	__ensure(resp.fds_size() == 2);
	fds[0] = resp.fds(0);
	fds[1] = resp.fds(1);
	return 0;
}

int Sysdeps<Socketpair>::operator()(int domain, int type_and_flags, int proto, int *fds) {
	constexpr int type_mask = int(0xF);
	constexpr int flags_mask = ~int(0xF);
	__ensure(!((type_and_flags & flags_mask) & ~(SOCK_CLOEXEC | SOCK_NONBLOCK)));

	SignalGuard sguard;

	managarm::posix::SockpairRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_domain(domain);
	req.set_socktype(type_and_flags & type_mask);
	req.set_protocol(proto);
	req.set_flags(type_and_flags & flags_mask);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::SockpairResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	__ensure(resp.fds_size() == 2);
	fds[0] = resp.fds(0);
	fds[1] = resp.fds(1);
	return 0;
}

int Sysdeps<MsgSend>::operator()(int sockfd, const struct msghdr *hdr, int flags, ssize_t *length) {
	SignalGuard sguard;
	mlibc::thread_testcancel();

	frg::small_vector<HelSgItem, 8, SysdepsAllocator> sglist{getSysdepsAllocator()};
	auto handle = getHandleForFd(sockfd);
	if (!handle)
		return EBADF;

	if(hdr->msg_iovlen > IOV_MAX)
		return EMSGSIZE;

	size_t overall_size = 0;
	for (int i = 0; i < hdr->msg_iovlen; i++) {
		HelSgItem item{
		    .buffer = hdr->msg_iov[i].iov_base,
		    .length = hdr->msg_iov[i].iov_len,
		};
		sglist.push_back(item);
		overall_size += hdr->msg_iov[i].iov_len;
	}

	managarm::fs::SendMsgRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_flags(flags);
	req.set_size(overall_size);

	req.set_has_cmsg_creds(false);
	req.set_has_cmsg_rights(false);
	for (auto cmsg = CMSG_FIRSTHDR(hdr); cmsg; cmsg = CMSG_NXTHDR(hdr, cmsg)) {
		__ensure(cmsg->cmsg_len >= sizeof(struct cmsghdr));
		if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_CREDENTIALS) {
			req.set_has_cmsg_creds(true);
			size_t size = cmsg->cmsg_len - CMSG_ALIGN(sizeof(struct cmsghdr));
			__ensure(size == sizeof(struct ucred));
			struct ucred creds;
			memcpy(&creds, CMSG_DATA(cmsg), sizeof(struct ucred));
			req.set_creds_pid(creds.pid);
			req.set_creds_uid(creds.uid);
			req.set_creds_gid(creds.gid);
		} else if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_RIGHTS) {
			req.set_has_cmsg_rights(true);
			size_t size = cmsg->cmsg_len - CMSG_ALIGN(sizeof(struct cmsghdr));
			__ensure(!(size % sizeof(int)));
			for (size_t off = 0; off < size; off += sizeof(int)) {
				int fd;
				memcpy(&fd, CMSG_DATA(cmsg) + off, sizeof(int));
				req.add_fds(fd);
			}
		} else {
			mlibc::infoLogger(
			) << "mlibc: sys_msg_send ignoring unsupported cmsg level "
			  << cmsg->cmsg_level << " type " << cmsg->cmsg_type << frg::endlog;
		}
	}

	req.set_cancellation_id(allocateCancellationId());

	auto [offer, send_head, send_tail, imbue_creds, send_data, send_addr, recv_resp] =
	    exchangeMsgsSyncCancelViaLane(
	        handle,
	        [&] {
		        managarm::fs::CancelOperation<SysdepsAllocator> cancelReq(getSysdepsAllocator());
		        cancelReq.set_cancellation_id(req.cancellation_id());
		        return helix_ng::offer(
		            helix_ng::sendBragiHeadOnly(cancelReq, getSysdepsAllocator()),
		            helix_ng::imbueCredentials()
		        );
	        },
	        helix_ng::offer(
	            helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
	            helix_ng::imbueCredentials(),
	            helix_ng::sendBufferSg(sglist.data(), hdr->msg_iovlen),
	            helix_ng::sendBuffer(hdr->msg_name, hdr->msg_namelen),
	            helix_ng::recvInline()
	        )
	    );

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(imbue_creds.error());
	HEL_CHECK(send_data.error());
	HEL_CHECK(send_addr.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SendMsgReply<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	*length = resp.size();
	return 0;
}

int Sysdeps<MsgRecv>::operator()(int sockfd, struct msghdr *hdr, int flags, ssize_t *length) {
	SignalGuard sguard;
	mlibc::thread_testcancel();

	if (!hdr->msg_iovlen) {
		return EMSGSIZE;
	}

	auto handle = getHandleForFd(sockfd);
	if (!handle)
		return EBADF;

	managarm::fs::RecvMsgRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_flags(flags);
	req.set_size(hdr->msg_iov[0].iov_len);
	req.set_addr_size(hdr->msg_namelen);
	req.set_ctrl_size(hdr->msg_controllen);
	req.set_cancellation_id(allocateCancellationId());

	auto [offer, send_req, imbue_creds, recv_resp, recv_addr, recv_data, recv_ctrl] =
	    exchangeMsgsSyncCancelViaLane(
	        handle,
	        [&] {
		        managarm::fs::CancelOperation<SysdepsAllocator> cancelReq(getSysdepsAllocator());
		        cancelReq.set_cancellation_id(req.cancellation_id());
		        return helix_ng::offer(
		            helix_ng::sendBragiHeadOnly(cancelReq, getSysdepsAllocator()),
		            helix_ng::imbueCredentials()
		        );
	        },
	        helix_ng::offer(
	            helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	            helix_ng::imbueCredentials(),
	            helix_ng::recvInline(),
	            helix_ng::recvBuffer(hdr->msg_name, hdr->msg_namelen),
	            helix_ng::recvBuffer(hdr->msg_iov[0].iov_base, hdr->msg_iov[0].iov_len),
	            helix_ng::recvBuffer(hdr->msg_control, hdr->msg_controllen)
	        )
	    );

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(imbue_creds.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::RecvMsgReply<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::fs::Errors::SUCCESS) {
		return resp.error() | toErrno;
	} else {
		__ensure(resp.error() == managarm::fs::Errors::SUCCESS);
		HEL_CHECK(recv_addr.error());
		HEL_CHECK(recv_data.error());
		HEL_CHECK(recv_ctrl.error());

		hdr->msg_namelen = resp.addr_size();
		hdr->msg_controllen = recv_ctrl.actualLength();
		hdr->msg_flags = resp.flags();
		*length = resp.ret_val();
		return 0;
	}
}

int Sysdeps<Pselect>::operator()(
    int num_fds,
    fd_set *read_set,
    fd_set *write_set,
    fd_set *except_set,
    const struct timespec *timeout,
    const sigset_t *sigmask,
    int *num_events
) {
	struct pollfd pfds[FD_SETSIZE];
	int pcount = 0;

	for (int i = 0; i < num_fds; i++) {
		short ev = 0;
		if (read_set && FD_ISSET(i, read_set))
			ev |= POLLIN;
		if (write_set && FD_ISSET(i, write_set))
			ev |= POLLOUT;
		if (except_set && FD_ISSET(i, except_set))
			ev |= POLLPRI;

		if (ev) {
			pfds[pcount].fd = i;
			pfds[pcount].events = ev;
			pcount++;
		}
	}

	if (auto e = sysdep<Ppoll>(pfds, pcount, timeout, sigmask, num_events); e)
		return e;

	if (read_set)
		FD_ZERO(read_set);
	if (write_set)
		FD_ZERO(write_set);
	if (except_set)
		FD_ZERO(except_set);

	int ready_count = 0;
	for (int i = 0; i < pcount; i++) {
		if (read_set && (pfds[i].revents & (POLLIN | POLLHUP | POLLERR))) {
			FD_SET(pfds[i].fd, read_set);
			ready_count++;
		}
		if (write_set && (pfds[i].revents & (POLLOUT | POLLHUP | POLLERR))) {
			FD_SET(pfds[i].fd, write_set);
			ready_count++;
		}
		if (except_set && (pfds[i].revents & (POLLPRI))) {
			FD_SET(pfds[i].fd, except_set);
			ready_count++;
		}
	}
	*num_events = ready_count;

	return 0;
}

int Sysdeps<Poll>::operator()(struct pollfd *fds, nfds_t count, int timeout, int *num_events) {
	SignalGuard sguard;
	mlibc::thread_testcancel();

	managarm::posix::EpollCallRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_timeout(timeout > 0 ? int64_t{timeout} * 1000000 : timeout);
	req.set_cancellation_id(allocateCancellationId());

	for (nfds_t i = 0; i < count; i++) {
		req.add_fds(fds[i].fd);
		req.add_events(fds[i].events);
	}

	auto [offer, send_req, send_tail, recv_resp] = exchangeMsgsSyncCancellable(
	    getPosixLane(),
	    req.cancellation_id(),
	    helix_ng::offer(
	        helix_ng::want_lane,
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
	        helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	auto conversation = offer.descriptor();
	HEL_CHECK(send_req.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	auto preamble = bragi::read_preamble(recv_resp);
	__ensure(!preamble.error());

	frg::vector<std::byte, SysdepsAllocator> tailBuffer{getSysdepsAllocator()};
	tailBuffer.resize(preamble.tail_size());
	auto [recv_tail] = exchangeMsgsSync(
		conversation.getHandle(), helix_ng::recvBuffer(tailBuffer.data(), tailBuffer.size())
	);

	HEL_CHECK(recv_tail.error());

	auto resp = *bragi::parse_head_tail<managarm::posix::EpollCallResponse>(
		recv_resp, tailBuffer, getSysdepsAllocator()
	);
	recv_resp.reset();

	if (resp.error() != managarm::posix::Errors::SUCCESS) {
		return resp.error() | toErrno;
	} else {
		__ensure(resp.events_size() == count);

		int m = 0;
		for (nfds_t i = 0; i < count; i++) {
			if (resp.events(i))
				m++;
			fds[i].revents = resp.events(i);
		}

		*num_events = m;
		return 0;
	}
}

int Sysdeps<Ppoll>::operator()(
    struct pollfd *fds,
    nfds_t count,
    const struct timespec *ts,
    const sigset_t *mask,
    int *num_events
) {
	uint64_t former = 0, seq = 0, err = 0, unused;

	if (mask) {
		HEL_CHECK(helSyscall2_3(
		    kHelObserveSuperCall + posix::superSigMask,
		    SIG_SETMASK,
		    *reinterpret_cast<const HelWord *>(mask),
		    &err,
		    &former,
		    &seq
		));
		__ensure(err == 0);
	}

	SignalGuard guard;
	mlibc::thread_testcancel();

	managarm::posix::EpollCallRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_timeout(ts ? (ts->tv_sec * 1'000'000'000 + ts->tv_nsec) : -1);
	req.set_cancellation_id(allocateCancellationId());
	req.set_signal_seq(seq);
	req.set_has_signal_seq(mask != nullptr);

	for (nfds_t i = 0; i < count; i++) {
		req.add_fds(fds[i].fd);
		req.add_events(fds[i].events);
	}

	auto [offer, send_req, send_tail, recv_resp] = exchangeMsgsSyncCancellable(
	    getPosixLane(),
	    req.cancellation_id(),
	    helix_ng::offer(
	        helix_ng::want_lane,
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
	        helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	auto conversation = offer.descriptor();
	HEL_CHECK(send_req.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	auto preamble = bragi::read_preamble(recv_resp);
	__ensure(!preamble.error());

	frg::vector<std::byte, SysdepsAllocator> tailBuffer{getSysdepsAllocator()};
	tailBuffer.resize(preamble.tail_size());
	auto [recv_tail] = exchangeMsgsSync(
	    conversation.getHandle(), helix_ng::recvBuffer(tailBuffer.data(), tailBuffer.size())
	);

	HEL_CHECK(recv_tail.error());

	auto resp = *bragi::parse_head_tail<managarm::posix::EpollCallResponse>(
	    recv_resp, tailBuffer, getSysdepsAllocator()
	);
	recv_resp.reset();

	if (mask) {
		HEL_CHECK(helSyscall2_3(
		    kHelObserveSuperCall + posix::superSigMask, SIG_SETMASK, former, &err, &unused, &unused
		));
		__ensure(err == 0);
	}

	if (resp.error() != managarm::posix::Errors::SUCCESS) {
		return resp.error() | toErrno;
	} else {
		__ensure(resp.events_size() == count);

		int m = 0;
		for (nfds_t i = 0; i < count; i++) {
			if (resp.events(i))
				m++;
			fds[i].revents = resp.events(i);
		}

		*num_events = m;
		return 0;
	}
}

int Sysdeps<EpollCreate>::operator()(int flags, int *fd) {
	// Some applications assume EPOLL_CLOEXEC and O_CLOEXEC to be the same.
	// They are on linux, but not yet on managarm.
	__ensure(!(flags & ~(EPOLL_CLOEXEC | O_CLOEXEC)));

	SignalGuard sguard;

	uint32_t proto_flags = 0;
	if (flags & EPOLL_CLOEXEC || flags & O_CLOEXEC)
		proto_flags |= managarm::posix::OpenFlags::OF_CLOEXEC;

	managarm::posix::EpollCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_flags(proto_flags);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::EpollCreateResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	*fd = resp.fd();
	return 0;
}

int Sysdeps<EpollCtl>::operator()(int epfd, int mode, int fd, struct epoll_event *ev) {
	SignalGuard sguard;

	managarm::posix::EpollCtlRequest<SysdepsAllocator> req(getSysdepsAllocator());
	if (mode == EPOLL_CTL_ADD) {
		__ensure(ev);
		req.set_op(managarm::posix::EpollCtlOp::EPOLL_ADD);
		req.set_flags(ev->events);
		req.set_cookie(ev->data.u64);
	} else if (mode == EPOLL_CTL_MOD) {
		__ensure(ev);
		req.set_op(managarm::posix::EpollCtlOp::EPOLL_MODIFY);
		req.set_flags(ev->events);
		req.set_cookie(ev->data.u64);
	} else if (mode == EPOLL_CTL_DEL) {
		req.set_op(managarm::posix::EpollCtlOp::EPOLL_DELETE);
	} else {
		return EINVAL;
	}
	req.set_fd(epfd);
	req.set_newfd(fd);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::EpollCtlResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<EpollPwait>::operator()(
    int epfd, struct epoll_event *ev, int n, int timeout, const sigset_t *sigmask, int *raised
) {
	if (!(timeout >= 0 || timeout == -1))
		return EINVAL;
	if (n <= 0)
		return EINVAL;

	SignalGuard sguard;

	managarm::posix::EpollWaitRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(epfd);
	req.set_size(n);
	req.set_timeout(timeout > 0 ? int64_t{timeout} * 1000000 : timeout);
	if (sigmask != nullptr) {
		req.set_sigmask(*reinterpret_cast<const int64_t *>(sigmask));
		req.set_sigmask_needed(true);
	} else {
		req.set_sigmask_needed(false);
	}

	auto [offer, send_req, recv_resp, recv_data] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline(),
	        helix_ng::recvBuffer(ev, n * sizeof(struct epoll_event))
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::EpollWaitResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	// Error responses do not include the event buffer.
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	HEL_CHECK(recv_data.error());
	__ensure(!(recv_data.actualLength() % sizeof(struct epoll_event)));
	*raised = recv_data.actualLength() / sizeof(struct epoll_event);
	return 0;
}

int Sysdeps<TimerfdCreate>::operator()(int clockid, int flags, int *fd) {
	SignalGuard sguard;

	managarm::posix::TimerFdCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_clock(clockid);
	req.set_flags(flags);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::TimerFdCreateResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	*fd = resp.fd();
	return 0;
}

int Sysdeps<TimerfdSettime>::operator()(
    int fd, int flags, const struct itimerspec *value, struct itimerspec *oldvalue
) {
	SignalGuard sguard;

	managarm::posix::TimerFdSetRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_flags(flags);
	req.set_value_sec(value->it_value.tv_sec);
	req.set_value_nsec(value->it_value.tv_nsec);
	req.set_interval_sec(value->it_interval.tv_sec);
	req.set_interval_nsec(value->it_interval.tv_nsec);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::TimerFdSetResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	if (oldvalue) {
		oldvalue->it_value.tv_sec = resp.value_sec();
		oldvalue->it_value.tv_nsec = resp.value_nsec();
		oldvalue->it_interval.tv_sec = resp.interval_sec();
		oldvalue->it_interval.tv_nsec = resp.interval_nsec();
	}

	return 0;
}

int Sysdeps<TimerfdGettime>::operator()(int fd, struct itimerspec *its) {
	SignalGuard sguard;

	managarm::posix::TimerFdGetRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::TimerFdGetResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	if (its) {
		its->it_value.tv_sec = resp.value_sec();
		its->it_value.tv_nsec = resp.value_nsec();
		its->it_interval.tv_sec = resp.interval_sec();
		its->it_interval.tv_nsec = resp.interval_nsec();
	} else {
		return EFAULT;
	}

	return 0;
}

int Sysdeps<SignalfdCreate>::operator()(const sigset_t *masks, int flags, int *fd) {
	__ensure(!(flags & ~(SFD_CLOEXEC | SFD_NONBLOCK)));

	uint32_t proto_flags = 0;
	if (flags & SFD_CLOEXEC)
		proto_flags |= managarm::posix::OpenFlags::OF_CLOEXEC;
	if (flags & SFD_NONBLOCK)
		proto_flags |= managarm::posix::OpenFlags::OF_NONBLOCK;

	SignalGuard sguard;

	managarm::posix::SignalfdCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_flags(proto_flags);
	req.set_sigset(*reinterpret_cast<const uint64_t *>(masks));
	req.set_fd(*fd);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::SignalfdCreateResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	*fd = resp.fd();
	return 0;
}

int Sysdeps<PidfdOpen>::operator()(pid_t pid, unsigned int flags, int *outfd) {
	SignalGuard sguard;

	managarm::posix::PidfdOpenRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_pid(pid);
	req.set_flags(flags);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::PidfdOpenResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*outfd = resp.fd();
	return 0;
}

int Sysdeps<PidfdGetpid>::operator()(int pidfd, pid_t *outpid) {
	SignalGuard sguard;

	managarm::posix::PidfdGetPidRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_pidfd(pidfd);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::PidfdGetPidResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*outpid = resp.pid();
	return 0;
}

int Sysdeps<PidfdSendSignal>::operator()(int pidfd, int sig, siginfo_t *info, unsigned int flags) {
	SignalGuard sguard;

	if (info) {
		mlibc::infoLogger() << "mlibc: pidfd_send_signal does not support passing siginfo_t info"
		                    << frg::endlog;
		return EINVAL;
	}

	managarm::posix::PidfdSendSignalRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_pidfd(pidfd);
	req.set_signal(sig);
	req.set_flags(flags);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::PidfdSendSignalResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Reboot>::operator()(int command) {
	if (command != RB_POWER_OFF && command != RB_AUTOBOOT) {
		mlibc::infoLogger(
		) << "mlibc: Anything other than power off or reboot is not supported yet!"
		  << frg::endlog;
		return EINVAL;
	}

	SignalGuard sguard;

	managarm::posix::RebootRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_cmd(command);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::RebootResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	return 0;
}

int Sysdeps<InotifyCreate>::operator()(int flags, int *fd) {
	__ensure(!(flags & ~(IN_CLOEXEC | IN_NONBLOCK)));

	SignalGuard sguard;

	uint32_t proto_flags = 0;
	if (flags & IN_CLOEXEC)
		proto_flags |= managarm::posix::OpenFlags::OF_CLOEXEC;
	if (flags & IN_NONBLOCK)
		proto_flags |= managarm::posix::OpenFlags::OF_NONBLOCK;

	managarm::posix::InotifyCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_flags(proto_flags);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::InotifyCreateResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	*fd = resp.fd();
	return 0;
}

int Sysdeps<InotifyAddWatch>::operator()(int ifd, const char *path, uint32_t mask, int *wd) {
	SignalGuard sguard;

	managarm::posix::InotifyAddRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(ifd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	req.set_flags(mask);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::InotifyAddResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*wd = resp.wd();
	return 0;
}

int Sysdeps<InotifyRmWatch>::operator()(int ifd, int wd) {
	SignalGuard sguard;

	managarm::posix::InotifyRmRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_ifd(ifd);
	req.set_wd(wd);

	auto [offer, send_head, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::InotifyRmReply<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<EventfdCreate>::operator()(unsigned int initval, int flags, int *fd) {
	if (flags & ~(EFD_NONBLOCK | EFD_CLOEXEC | EFD_SEMAPHORE))
		return EINVAL;

	SignalGuard sguard;

	uint32_t proto_flags = 0;
	if (flags & EFD_NONBLOCK)
		proto_flags |= managarm::posix::EventFdFlags::NONBLOCK;
	if (flags & EFD_CLOEXEC)
		proto_flags |= managarm::posix::EventFdFlags::CLOEXEC;
	if (flags & EFD_SEMAPHORE)
		proto_flags |= managarm::posix::EventFdFlags::SEMAPHORE;

	managarm::posix::EventfdCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_flags(proto_flags);
	req.set_initval(initval);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::EventfdCreateResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	*fd = resp.fd();
	return 0;
}

int Sysdeps<Open>::operator()(const char *path, int flags, mode_t mode, int *fd) {
	return sysdep<Openat>(AT_FDCWD, path, flags, mode, fd);
}

int Sysdeps<Openat>::operator()(int dirfd, const char *path, int flags, mode_t mode, int *fd) {
	SignalGuard sguard;

	mlibc::thread_testcancel();

	// We do not support O_TMPFILE.
	if ((flags & O_TMPFILE) == O_TMPFILE)
		return EOPNOTSUPP;

	uint32_t proto_flags = 0;
	if (flags & O_APPEND)
		proto_flags |= managarm::posix::OpenFlags::OF_APPEND;
	if (flags & O_CREAT)
		proto_flags |= managarm::posix::OpenFlags::OF_CREATE;
	if (flags & O_EXCL)
		proto_flags |= managarm::posix::OpenFlags::OF_EXCLUSIVE;
	if (flags & O_NONBLOCK)
		proto_flags |= managarm::posix::OpenFlags::OF_NONBLOCK;
	if (flags & O_TRUNC)
		proto_flags |= managarm::posix::OpenFlags::OF_TRUNC;

	if (flags & O_CLOEXEC)
		proto_flags |= managarm::posix::OpenFlags::OF_CLOEXEC;
	if (flags & O_NOCTTY)
		proto_flags |= managarm::posix::OpenFlags::OF_NOCTTY;
	if (flags & O_NOFOLLOW)
		proto_flags |= managarm::posix::OpenFlags::OF_NOFOLLOW;
	if ((flags & O_TMPFILE) == O_DIRECTORY)
		proto_flags |= managarm::posix::OpenFlags::OF_DIRECTORY;

	if (flags & O_PATH)
		proto_flags |= managarm::posix::OpenFlags::OF_PATH;
	else if ((flags & O_ACCMODE) == O_RDONLY)
		proto_flags |= managarm::posix::OpenFlags::OF_RDONLY;
	else if ((flags & O_ACCMODE) == O_WRONLY)
		proto_flags |= managarm::posix::OpenFlags::OF_WRONLY;
	else if ((flags & O_ACCMODE) == O_RDWR)
		proto_flags |= managarm::posix::OpenFlags::OF_RDWR;

	managarm::posix::OpenAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(dirfd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	req.set_flags(proto_flags);
	req.set_mode(mode);

	auto [offer, sendHead, sendTail, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendHead.error());
	HEL_CHECK(sendTail.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::OpenAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*fd = resp.fd();
	return 0;
}

int Sysdeps<Mkfifoat>::operator()(int dirfd, const char *path, mode_t mode) {
	SignalGuard sguard;

	managarm::posix::MkfifoAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(dirfd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	req.set_mode(mode);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::MkfifoAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Mknodat>::operator()(int dirfd, const char *path, int mode, int dev) {
	SignalGuard sguard;

	managarm::posix::MknodAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_dirfd(dirfd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	req.set_mode(mode);
	req.set_device(dev);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::MknodAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Read>::operator()(int fd, void *data, size_t max_size, ssize_t *bytes_read) {
	SignalGuard sguard;
	mlibc::thread_testcancel();

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::ReadRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(max_size);
	req.set_cancellation_id(allocateCancellationId());

	auto [offer, send_req, imbue_creds, recv_resp, recv_data] = exchangeMsgsSyncCancelViaLane(
	    handle,
	    [&] {
	        managarm::fs::CancelOperation<SysdepsAllocator> cancelReq(getSysdepsAllocator());
	        cancelReq.set_cancellation_id(req.cancellation_id());
	        return helix_ng::offer(
	            helix_ng::sendBragiHeadOnly(cancelReq, getSysdepsAllocator()),
	            helix_ng::imbueCredentials()
	        );
	    },
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::imbueCredentials(),
	        helix_ng::recvInline(),
	        helix_ng::recvBuffer(data, max_size)
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(imbue_creds.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	HEL_CHECK(recv_data.error());

	*bytes_read = recv_data.actualLength();
	return resp.error() | toErrno;
}

namespace {

int iovecsSize(const struct iovec *iovs, int iovc, size_t *overall_size) {
	if (iovc < 0 || iovc > IOV_MAX)
		return EINVAL;

	size_t size = 0;
	for (int i = 0; i < iovc; i++) {
		if (SSIZE_MAX - size < iovs[i].iov_len)
			return EINVAL;
		size += iovs[i].iov_len;
	}
	*overall_size = size;
	return 0;
}

// Reads once and scatters the data: reading each iovec separately would drop data that
// was already read when a later read fails (e.g., EAGAIN on a non-blocking socket),
// and it could block after data was already received.
template <typename F>
int readScattered(const struct iovec *iovs, int iovc, ssize_t *bytes_read, F read) {
	SignalGuard sguard;
	mlibc::thread_testcancel();

	size_t overall_size = 0;
	if (int e = iovecsSize(iovs, iovc, &overall_size); e)
		return e;

	if (iovc == 1)
		return read(iovs[0].iov_base, iovs[0].iov_len, bytes_read);

	frg::vector<char, SysdepsAllocator> buffer{getSysdepsAllocator()};
	buffer.resize(overall_size);
	ssize_t count = 0;
	if (int e = read(buffer.data(), overall_size, &count); e)
		return e;

	size_t offset = 0;
	for (int i = 0; i < iovc && offset < static_cast<size_t>(count); i++) {
		size_t chunk = frg::min(iovs[i].iov_len, static_cast<size_t>(count) - offset);
		if (chunk)
			memcpy(iovs[i].iov_base, buffer.data() + offset, chunk);
		offset += chunk;
	}
	*bytes_read = count;
	return 0;
}

} // namespace

int Sysdeps<Readv>::operator()(int fd, const struct iovec *iovs, int iovc, ssize_t *bytes_read) {
	return readScattered(iovs, iovc, bytes_read, [&](void *data, size_t size, ssize_t *count) {
		return sysdep<Read>(fd, data, size, count);
	});
}

int Sysdeps<Write>::operator()(int fd, const void *data, size_t size, ssize_t *bytes_written) {
	SignalGuard sguard;

	mlibc::thread_testcancel();

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::WriteRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(size);

	auto [offer, send_req, imbue_creds, send_data, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::imbueCredentials(),
	        helix_ng::sendBuffer(data, size),
	        helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(imbue_creds.error());
	HEL_CHECK(send_data.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	if (bytes_written)
		*bytes_written = resp.size();

	return 0;
}

int Sysdeps<Writev>::operator()(int fd, const struct iovec *iovs, int iovc, ssize_t *bytes_written) {
	SignalGuard sguard;

	mlibc::thread_testcancel();

	size_t overall_size = 0;
	if (int e = iovecsSize(iovs, iovc, &overall_size); e)
		return e;

	frg::small_vector<HelSgItem, 8, SysdepsAllocator> sglist{getSysdepsAllocator()};
	for (int i = 0; i < iovc; i++) {
		HelSgItem item{
		    .buffer = iovs[i].iov_base,
		    .length = iovs[i].iov_len,
		};
		sglist.push_back(item);
	}

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::WriteRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(overall_size);

	auto [offer, send_req, imbue_creds, send_data, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::imbueCredentials(),
	        helix_ng::sendBufferSg(sglist.data(), iovc),
	        helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(imbue_creds.error());
	HEL_CHECK(send_data.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	if (bytes_written)
		*bytes_written = resp.size();

	return 0;
}

int Sysdeps<Pread>::operator()(int fd, void *buf, size_t n, off_t off, ssize_t *bytes_read) {
	SignalGuard sguard;

	mlibc::thread_testcancel();

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::PreadRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(n);
	req.set_offset(off);

	auto [offer, send_req, imbue_creds, recv_resp, recv_data] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::imbueCredentials(),
	        helix_ng::recvInline(),
	        helix_ng::recvBuffer(buf, n)
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(imbue_creds.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() == managarm::fs::Errors::END_OF_FILE) {
		*bytes_read = 0;
		return 0;
	} else if (resp.error() == managarm::fs::Errors::SUCCESS) {
		HEL_CHECK(recv_data.error());
		*bytes_read = recv_data.actualLength();
		return 0;
	}

	return resp.error() | toErrno;
}

int Sysdeps<Pwrite>::operator()(int fd, const void *buf, size_t n, off_t off, ssize_t *bytes_written) {
	SignalGuard sguard;

	mlibc::thread_testcancel();

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::PwriteRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(n);
	req.set_offset(off);

	auto [offer, send_head, imbue_creds, to_write, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::imbueCredentials(),
	        helix_ng::sendBuffer(buf, n),
	        helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(imbue_creds.error());
	HEL_CHECK(to_write.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	*bytes_written = resp.size();
	return 0;
}

int Sysdeps<Preadv>::operator()(int fd, const struct iovec *iovs, int iovc, off_t off, ssize_t *bytes_read) {
	return readScattered(iovs, iovc, bytes_read, [&](void *data, size_t size, ssize_t *count) {
		return sysdep<Pread>(fd, data, size, off, count);
	});
}

int Sysdeps<Pwritev>::operator()(int fd, const struct iovec *iovs, int iovc, off_t off, ssize_t *bytes_written) {
	SignalGuard sguard;

	mlibc::thread_testcancel();

	size_t overall_size = 0;
	if (int e = iovecsSize(iovs, iovc, &overall_size); e)
		return e;

	frg::small_vector<HelSgItem, 8, SysdepsAllocator> sglist{getSysdepsAllocator()};
	for (int i = 0; i < iovc; i++) {
		HelSgItem item{
		    .buffer = iovs[i].iov_base,
		    .length = iovs[i].iov_len,
		};
		sglist.push_back(item);
	}

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::PwriteRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(overall_size);
	req.set_offset(off);

	auto [offer, send_head, imbue_creds, to_write, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::imbueCredentials(),
	        helix_ng::sendBufferSg(sglist.data(), iovc),
	        helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(imbue_creds.error());
	HEL_CHECK(to_write.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	*bytes_written = resp.size();
	return 0;
}

int Sysdeps<Seek>::operator()(int fd, off_t offset, int whence, off_t *new_offset) {
	SignalGuard sguard;

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::CntRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_rel_offset(offset);

	if (whence == SEEK_SET) {
		req.set_req_type(managarm::fs::CntReqType::SEEK_ABS);
	} else if (whence == SEEK_CUR) {
		req.set_req_type(managarm::fs::CntReqType::SEEK_REL);
	} else if (whence == SEEK_END) {
		req.set_req_type(managarm::fs::CntReqType::SEEK_EOF);
	} else {
		return EINVAL;
	}

	frg::string<SysdepsAllocator> ser(getSysdepsAllocator());
	req.SerializeToString(&ser);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(helix_ng::sendBuffer(ser.data(), ser.size()), helix_ng::recvInline())
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	*new_offset = resp.offset();
	return 0;
}

int Sysdeps<Close>::operator()(int fd) {
	SignalGuard sguard;
	mlibc::thread_testcancel();

	managarm::posix::CloseRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::CloseResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());

	return resp.error() | toErrno;
}

int Sysdeps<Dup>::operator()(int fd, int flags, int *newfd) {
	SignalGuard sguard;

	__ensure(!(flags & ~(O_CLOEXEC)));

	uint32_t proto_flags = 0;
	if (flags & O_CLOEXEC)
		proto_flags |= managarm::posix::OpenFlags::OF_CLOEXEC;

	managarm::posix::DupRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_flags(proto_flags);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::DupResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*newfd = resp.fd();
	return 0;
}

int Sysdeps<Dup2>::operator()(int fd, int flags, int newfd) { return do_dup2(fd, flags, newfd, false, nullptr); }

int Sysdeps<Stat>::operator()(fsfd_target fsfdt, int fd, const char *path, int flags, struct stat *result) {
	SignalGuard sguard;

	managarm::posix::FstatAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	if (fsfdt == fsfd_target::path) {
		req.set_fd(AT_FDCWD);
		req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	} else if (fsfdt == fsfd_target::fd) {
		flags |= AT_EMPTY_PATH;
		req.set_fd(fd);
	} else {
		__ensure(fsfdt == fsfd_target::fd_path);
		req.set_fd(fd);
		req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	}

	if (!(flags & AT_EMPTY_PATH) && (!path || !strlen(path))) {
		return ENOENT;
	}

	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FstatAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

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

int Sysdeps<Statx>::operator()(int dirfd, const char *pathname, int flags, unsigned int mask, struct statx *statxbuf) {
	SignalGuard sguard;

	managarm::posix::FstatAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	if (pathname)
		req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), pathname));
	req.set_fd(dirfd);

	if (flags
	    & ~(AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH | AT_NO_AUTOMOUNT | AT_STATX_SYNC_AS_STAT
	        | AT_STATX_FORCE_SYNC | AT_STATX_DONT_SYNC)) {
		return EINVAL;
	}

	if (!(flags & AT_EMPTY_PATH) && (!pathname || !strlen(pathname))) {
		return ENOENT;
	}

	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FstatAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	else {
		__ensure(resp.error() == managarm::posix::Errors::SUCCESS);
		memset(statxbuf, 0, sizeof(struct statx));

		switch (resp.file_type()) {
			case managarm::posix::FileType::FT_REGULAR:
				statxbuf->stx_mode = S_IFREG;
				break;
			case managarm::posix::FileType::FT_DIRECTORY:
				statxbuf->stx_mode = S_IFDIR;
				break;
			case managarm::posix::FileType::FT_SYMLINK:
				statxbuf->stx_mode = S_IFLNK;
				break;
			case managarm::posix::FileType::FT_CHAR_DEVICE:
				statxbuf->stx_mode = S_IFCHR;
				break;
			case managarm::posix::FileType::FT_BLOCK_DEVICE:
				statxbuf->stx_mode = S_IFBLK;
				break;
			case managarm::posix::FileType::FT_SOCKET:
				statxbuf->stx_mode = S_IFSOCK;
				break;
			case managarm::posix::FileType::FT_FIFO:
				statxbuf->stx_mode = S_IFIFO;
				break;
			default:
				__ensure(!resp.file_type());
		}

		statxbuf->stx_mask = mask; // TODO: Properly?
		statxbuf->stx_dev_major = major(resp.stat_dev());
		statxbuf->stx_dev_minor = minor(resp.stat_dev());
		statxbuf->stx_ino = resp.fs_inode();
		statxbuf->stx_mode |= resp.mode();
		statxbuf->stx_nlink = resp.num_links();
		statxbuf->stx_uid = resp.uid();
		statxbuf->stx_gid = resp.gid();
		statxbuf->stx_rdev_major = major(resp.ref_devnum());
		statxbuf->stx_rdev_minor = minor(resp.ref_devnum());
		statxbuf->stx_size = resp.file_size();
		statxbuf->stx_atime.tv_sec = resp.atime_secs();
		statxbuf->stx_atime.tv_nsec = resp.atime_nanos();
		statxbuf->stx_mtime.tv_sec = resp.mtime_secs();
		statxbuf->stx_mtime.tv_nsec = resp.mtime_nanos();
		statxbuf->stx_ctime.tv_sec = resp.ctime_secs();
		statxbuf->stx_ctime.tv_nsec = resp.ctime_nanos();
		statxbuf->stx_blksize = 4096;
		statxbuf->stx_blocks = resp.file_size() / 512 + 1;
		statxbuf->stx_attributes = resp.statx_attr();
		statxbuf->stx_attributes_mask = resp.statx_attr_mask();
		statxbuf->stx_mnt_id = resp.mount_id();
		return 0;
	}
}

int Sysdeps<Readlink>::operator()(const char *path, void *data, size_t max_size, ssize_t *length) {
	return sysdep<Readlinkat>(AT_FDCWD, path, data, max_size, length);
}

int Sysdeps<Readlinkat>::operator()(int dirfd, const char *path, void *data, size_t max_size, ssize_t *length) {
	SignalGuard sguard;

	managarm::posix::ReadlinkAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(dirfd);
	req.set_size(max_size);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));

	auto [offer, send_head, send_tail, recv_resp, recv_data] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
	        helix_ng::recvInline(),
	        helix_ng::recvBuffer(data, max_size)
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::ReadlinkAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*length = recv_data.actualLength();
	return 0;
}

int Sysdeps<Rmdir>::operator()(const char *path) {
	SignalGuard sguard;

	managarm::posix::RmdirRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::RmdirResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Ftruncate>::operator()(int fd, off_t size) {
	SignalGuard sguard;

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::TruncateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(size);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Fallocate>::operator()(int fd, off_t offset, off_t size) {
	SignalGuard sguard;

	auto handle = getHandleForFd(fd);
	if (!handle)
		return EBADF;

	managarm::fs::FallocateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_rel_offset(offset);
	req.set_size(size);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Unlinkat>::operator()(int fd, const char *path, int flags) {
	SignalGuard sguard;

	managarm::posix::UnlinkAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::UnlinkAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Access>::operator()(const char *path, int mode) { return sysdep<Faccessat>(AT_FDCWD, path, mode, 0); }

int Sysdeps<Faccessat>::operator()(int dirfd, const char *pathname, int, int flags) {
	SignalGuard sguard;

	managarm::posix::AccessAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), pathname));
	req.set_fd(dirfd);
	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::AccessAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Flock>::operator()(int fd, int opts) {
	SignalGuard sguard;

	managarm::fs::CntRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_req_type(managarm::fs::CntReqType::FLOCK);
	req.set_fd(fd);
	req.set_flock_flags(opts);
	auto handle = getHandleForFd(fd);
	if (!handle) {
		return EBADF;
	}

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::fs::SvrResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::fs::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Isatty>::operator()(int fd) {
	SignalGuard sguard;

	managarm::posix::IsTtyRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);

	auto [offer, sendReq, recvResp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::posix::IsTtyResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	if (resp.mode())
		return 0;
	return ENOTTY;
}

int Sysdeps<Chmod>::operator()(const char *pathname, mode_t mode) {
	return sysdep<Fchmodat>(AT_FDCWD, pathname, mode, 0);
}

int Sysdeps<Fchmod>::operator()(int fd, mode_t mode) { return sysdep<Fchmodat>(fd, "", mode, AT_EMPTY_PATH); }

int Sysdeps<Fchmodat>::operator()(int fd, const char *pathname, mode_t mode, int flags) {
	SignalGuard sguard;

	managarm::posix::FchmodAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(fd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), pathname));
	req.set_mode(mode);
	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FchmodAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Fchownat>::operator()(int dirfd, const char *pathname, uid_t owner, gid_t group, int flags) {
	SignalGuard sguard;

	managarm::posix::FchownAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(dirfd);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), pathname));
	req.set_uid(owner);
	req.set_gid(group);
	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FchownAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Umask>::operator()(mode_t mode, mode_t *old) {
	SignalGuard sguard;

	managarm::posix::UmaskRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_newmask(mode);

	auto [offer, send_head, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::UmaskResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	*old = resp.oldmask();

	return 0;
}

int Sysdeps<Utimensat>::operator()(int dirfd, const char *pathname, const struct timespec times[2], int flags) {
	SignalGuard sguard;

	// posix cannot see the pointer; like Linux, a null pathname operates on dirfd itself.
	if (pathname == nullptr) {
		if (dirfd == AT_FDCWD)
			return EFAULT;
		// Only futimens() passes a null pathname (without flags): the utimensat() wrapper rejects it.
		__ensure(!flags);
		flags = AT_EMPTY_PATH;
	}

	managarm::posix::UtimensAtRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_fd(dirfd);
	if (pathname != nullptr)
		req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), pathname));
	if (times) {
		req.set_atimeSec(times[0].tv_sec);
		req.set_atimeNsec(times[0].tv_nsec);
		req.set_mtimeSec(times[1].tv_sec);
		req.set_mtimeNsec(times[1].tv_nsec);
	} else {
		req.set_atimeSec(UTIME_NOW);
		req.set_atimeNsec(UTIME_NOW);
		req.set_mtimeSec(UTIME_NOW);
		req.set_mtimeNsec(UTIME_NOW);
	}
	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::UtimensAtResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<GetEntropy>::operator()(void *buffer, size_t length) {
	SignalGuard sguard;
	auto p = reinterpret_cast<char *>(buffer);
	size_t n = 0;

	while (n < length) {
		size_t chunk;
		HEL_CHECK(helGetRandomBytes(p + n, length - n, &chunk));
		n += chunk;
	}

	return 0;
}

int Sysdeps<GetHostname>::operator()(char *buffer, size_t bufsize) {
	struct utsname buf;
	if (int e = sysdep<Uname>(&buf); e)
		return e;
	size_t length = strlen(buf.nodename);
	if (length >= bufsize)
		return ENAMETOOLONG;
	memcpy(buffer, buf.nodename, length + 1);
	return 0;
}

int Sysdeps<SetHostname>::operator()(const char *buffer, size_t bufsize) {
	if (bufsize > sizeof(utsname::nodename) - 1)
		return EINVAL;

	SignalGuard sguard;

	managarm::posix::SetHostnameRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_name(frg::string<SysdepsAllocator>(getSysdepsAllocator(), buffer, bufsize));

	auto [offer, send_req, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::SetHostnameResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	return 0;
}

int Sysdeps<GetDomainname>::operator()(char *buffer, size_t bufsize) {
	struct utsname buf;
	if (int e = sysdep<Uname>(&buf); e)
		return e;
#if defined(_GNU_SOURCE)
	const char *domainname = buf.domainname;
#else
	const char *domainname = buf.__domainname;
#endif
	size_t length = strlen(domainname);
	if (length >= bufsize)
		return EINVAL;
	memcpy(buffer, domainname, length + 1);
	return 0;
}

int Sysdeps<SetDomainname>::operator()(const char *buffer, size_t bufsize) {
	if (bufsize > sizeof(utsname::nodename) - 1)
		return EINVAL;

	SignalGuard sguard;

	managarm::posix::SetDomainnameRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_name(frg::string<SysdepsAllocator>(getSysdepsAllocator(), buffer, bufsize));

	auto [offer, send_req, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::SetDomainnameResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	return 0;
}

int Sysdeps<Fsync>::operator()(int fd) {
	return doSynchronize(fd, managarm::posix::SynchronizeScope::FILE,
		0);
}

void Sysdeps<Sync>::operator()() {
	(void)doSynchronize(-1, managarm::posix::SynchronizeScope::ALL,
		0);
}

int Sysdeps<Syncfs>::operator()(int fd) {
	return doSynchronize(fd, managarm::posix::SynchronizeScope::FILESYSTEM,
		0);
}

int Sysdeps<MemfdCreate>::operator()(const char *name, int flags, int *fd) {
	SignalGuard sguard;

	managarm::posix::MemFdCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_name(frg::string<SysdepsAllocator>(getSysdepsAllocator(), name));
	req.set_flags(flags);

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::MemFdCreateResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	*fd = resp.fd();
	return 0;
}

int Sysdeps<Uname>::operator()(struct utsname *buf) {
	if (!buf)
		return EFAULT;

	SignalGuard sguard;

	managarm::posix::UnameRequest<SysdepsAllocator> req(getSysdepsAllocator());

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::want_lane,
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	auto conversation = offer.descriptor();
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	auto preamble = bragi::read_preamble(recv_resp);
	__ensure(!preamble.error());

	frg::vector<std::byte, SysdepsAllocator> tailBuffer{getSysdepsAllocator()};
	tailBuffer.resize(preamble.tail_size());
	auto [recv_tail] = exchangeMsgsSync(
	    conversation.getHandle(), helix_ng::recvBuffer(tailBuffer.data(), tailBuffer.size())
	);

	HEL_CHECK(recv_tail.error());

	auto resp = *bragi::parse_head_tail<managarm::posix::UnameResponse>(
	    recv_resp, tailBuffer, getSysdepsAllocator()
	);
	recv_resp.reset();

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	auto copyField = [](char (&field)[sizeof(utsname::sysname)], const auto &str) {
		size_t length = frg::min(str.size(), sizeof(field) - 1);
		memcpy(field, str.data(), length);
		field[length] = '\0';
	};
	copyField(buf->sysname, resp.sysname());
	copyField(buf->nodename, resp.nodename());
	copyField(buf->release, resp.release());
	copyField(buf->version, resp.version());
	copyField(buf->machine, resp.machine());
#if defined(_GNU_SOURCE)
	copyField(buf->domainname, resp.domainname());
#else
	copyField(buf->__domainname, resp.domainname());
#endif

	return 0;
}

int Sysdeps<Madvise>::operator()(void *, size_t, int) {
	mlibc::infoLogger() << "mlibc: sys_madvise is a stub!" << frg::endlog;
	return 0;
}

int Sysdeps<Ptsname>::operator()(int fd, char *buffer, size_t length) {
	int index;
	if (int e = sysdep<Ioctl>(fd, TIOCGPTN, &index, nullptr); e)
		return e;
	if ((size_t)snprintf(buffer, length, "/dev/pts/%d", index) >= length) {
		return ERANGE;
	}
	return 0;
}

int Sysdeps<Unlockpt>::operator()(int fd) {
	int unlock = 0;

	if (int e = sysdep<Ioctl>(fd, TIOCSPTLCK, &unlock, nullptr); e)
		return e;

	return 0;
}

int Sysdeps<SetRlimit>::operator()(int resource, const struct rlimit *limit) {
	switch (resource) {
		case RLIMIT_NOFILE: {
			SignalGuard sguard;

			managarm::posix::SetResourceLimitRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_resource(resource);
			req.set_cur(limit->rlim_cur);
			req.set_max(limit->rlim_max);

			auto [offer, send_req, recv_resp] = exchangeMsgsSync(
			    getPosixLane(),
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
			    )
			);

			HEL_CHECK(offer.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());

			managarm::posix::SetResourceLimitResponse<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			return resp.error() | toErrno;
		}
		default:
			mlibc::infoLogger() << "mlibc: unhandled rlimit resource " << resource << frg::endlog;
			return EINVAL;
	}
}

int Sysdeps<GetRlimit>::operator()(int resource, struct rlimit *limit) {
	switch (resource) {
		case RLIMIT_NOFILE:
			limit->rlim_cur = getFileTableSize();
			limit->rlim_max = getFileTableSize();
			return 0;
		default:
			return EINVAL;
	}
}

int Sysdeps<Sysconf>::operator()(int num, long *ret) {
	switch (num) {
		case _SC_OPEN_MAX: {
			struct rlimit ru;
			if (int e = sysdep<GetRlimit>(RLIMIT_NOFILE, &ru); e) {
				return e;
			}
			*ret = (ru.rlim_cur == RLIM_INFINITY) ? -1 : ru.rlim_cur;
			break;
		}
		case _SC_PHYS_PAGES:
		case _SC_AVPHYS_PAGES: {
			// defer these to the generic implementation.
			return EINVAL;
		}
		case _SC_CHILD_MAX:
			*ret = -1;
			return 0;
		default: {
			SignalGuard sguard;

			managarm::posix::SysconfRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_num(num);

			auto [offer, send_req, recv_resp] = exchangeMsgsSync(
			    getPosixLane(),
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
			    )
			);

			HEL_CHECK(offer.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());

			managarm::posix::SysconfResponse<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			if (resp.error() != managarm::posix::Errors::SUCCESS)
				return resp.error() | toErrno;

			*ret = resp.value();
			return 0;
		}
	}

	return 0;
}

int Sysdeps<Sysinfo>::operator()(struct sysinfo *info) {
	SignalGuard sguard;

	managarm::posix::GetMemoryInformationRequest<SysdepsAllocator> req(getSysdepsAllocator());

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::GetMemoryInformationResponse resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	FILE *uptime = fopen("/proc/uptime", "r");
	__ensure(uptime);
	int uptime_sec;
	int uptime_msec;
	int idle_sec;
	int idle_msec;
	fscanf(uptime, "%d.%d %d.%d", &uptime_sec, &uptime_msec, &idle_sec, &idle_msec);
	fclose(uptime);

	// TODO: fill in missing fields.
	*info = {};
	info->uptime = uptime_sec;
	info->totalram = resp.total_usable_memory();
	info->freeram = resp.available_memory();
	info->mem_unit = resp.memory_unit();

	return 0;
}

static int do_statfs(int fd, const char *path, struct statfs *buf) {
	SignalGuard sguard;

	managarm::posix::FstatfsRequest<SysdepsAllocator> req(getSysdepsAllocator());

	if (path) {
		req.set_fd(-1);
		req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	} else {
		req.set_fd(fd);
	}

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FstatfsResponse resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	memset(buf, 0, sizeof(struct statfs));
	buf->f_type = resp.fstype();
	buf->f_bsize = resp.block_size();
	buf->f_blocks = resp.num_blocks();
	buf->f_bfree = resp.blocks_free();
	buf->f_bavail = resp.blocks_free_user();
	buf->f_files = resp.num_inodes();
	buf->f_ffree = resp.inodes_free();
	buf->f_fsid.__val[0] = resp.fsid0();
	buf->f_fsid.__val[1] = resp.fsid1();
	buf->f_namelen = resp.max_name_length();
	buf->f_frsize = resp.fragment_size();
	buf->f_flags = resp.flags();

	return 0;
}

int Sysdeps<Statfs>::operator()(const char *path, struct statfs *buf) {
	return do_statfs(-1, path, buf);
}

int Sysdeps<Fstatfs>::operator()(int fd, struct statfs *buf) {
	return do_statfs(fd, nullptr, buf);
}

int Sysdeps<Prctl>::operator()(int option, va_list va, int *out) {
	SignalGuard sguard;

	switch (option) {
		case PR_CAPBSET_READ:
			// TODO: Implement PR_CAPBSET read if we ever support capabilities
			*out = 1;
			return 0;
		case PR_SET_NAME: {
			const auto name = va_arg(va, char *);
			*out = 0;
			return pthread_setname_np(pthread_self(), name);
		}
		case PR_GET_NAME: {
			const auto name = va_arg(va, char *);
			*out = 0;
			return pthread_getname_np(pthread_self(), name, 16);
		}
		case PR_SET_PDEATHSIG: {
			managarm::posix::ParentDeathSignalRequest<SysdepsAllocator> req{getSysdepsAllocator()};
			const auto value = va_arg(va, int);
			req.set_signal(value);

			auto [offer, send_req, recv_resp] = exchangeMsgsSync(
			    getPosixLane(),
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
			    )
			);

			HEL_CHECK(offer.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());

			managarm::posix::ParentDeathSignalResponse resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			if (resp.error() != managarm::posix::Errors::SUCCESS)
				return resp.error() | toErrno;
			*out = 0;
			return 0;
		}
		case PR_GET_DUMPABLE: {
			managarm::posix::ProcessDumpableRequest<SysdepsAllocator> req{getSysdepsAllocator()};

			auto [offer, send_req, recv_resp] = exchangeMsgsSync(
			    getPosixLane(),
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());

			managarm::posix::ProcessDumpableResponse resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::posix::Errors::SUCCESS)
				return resp.error() | toErrno;
			*out = resp.value();
			return 0;
		}
		case PR_SET_DUMPABLE: {
			const auto dumpable = va_arg(va, long);
			managarm::posix::ProcessDumpableRequest<SysdepsAllocator> req{getSysdepsAllocator()};
			req.set_set(1);
			req.set_new_value(dumpable);

			auto [offer, send_req, recv_resp] = exchangeMsgsSync(
			    getPosixLane(),
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()), helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());

			managarm::posix::ProcessDumpableResponse resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::posix::Errors::SUCCESS)
				return resp.error() | toErrno;
			*out = 0;
			return 0;
		}
		default:
			mlibc::infoLogger() << "mlibc: prctl: operation: " << option << " unimplemented!"
			                    << frg::endlog;
			return EINVAL;
	}
}

static int do_statvfs(int fd, const char *path, struct statvfs *buf) {
	SignalGuard sguard;

	managarm::posix::FstatfsRequest<SysdepsAllocator> req(getSysdepsAllocator());

	if (path) {
		req.set_fd(-1);
		req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), path));
	} else {
		req.set_fd(fd);
	}

	auto [offer, send_head, send_tail, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()), helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_head.error());
	HEL_CHECK(send_tail.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::FstatfsResponse resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	memset(buf, 0, sizeof(struct statvfs));
	buf->f_bsize = resp.block_size();
	buf->f_frsize = resp.fragment_size();
	buf->f_blocks = resp.num_blocks();
	buf->f_bfree = resp.blocks_free();
	buf->f_bavail = resp.blocks_free_user();
	buf->f_files = resp.num_inodes();
	buf->f_ffree = resp.inodes_free();
	buf->f_favail = resp.inodes_free_user();
	buf->f_fsid = (static_cast<uint64_t>(resp.fsid0()) << 32) | resp.fsid1();
	buf->f_flag = resp.flags();
	buf->f_namemax = resp.max_name_length();

	return 0;
}

int Sysdeps<Statvfs>::operator()(const char *path, struct statvfs *buf) {
	return do_statvfs(-1, path, buf);
}

int Sysdeps<Fstatvfs>::operator()(int fd, struct statvfs *buf) {
	return do_statvfs(fd, nullptr, buf);
}

int Sysdeps<GetPriority>::operator()(int, id_t, int *value) {
	mlibc::infoLogger() << "\e[35mmlibc: getpriority() always returns 0\e[39m" << frg::endlog;
	*value = 0;
	return 0;
}

int Sysdeps<SetPriority>::operator()(int, id_t, int) {
	mlibc::infoLogger() << "\e[35mmlibc: setpriority() is a stub\e[39m" << frg::endlog;
	return 0;
}

// We don't implement name_to_handle_at, EOPNOTSUPP will cause systemd to fall through to backup options
int Sysdeps<NameToHandleAt>::operator()(int, const char *, struct file_handle *, int *, int) { return EOPNOTSUPP; }

int Sysdeps<SetGroups>::operator()(size_t size, const gid_t *list) {
	SignalGuard sguard;

	managarm::posix::SetGroupsRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_entries(size);

	auto [offer, send_req, send_list, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::sendBuffer(list, sizeof(*list) * size),
	        helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(send_list.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::SetGroupsResponse resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;
	return 0;
}

int Sysdeps<GetGroups>::operator()(size_t size, gid_t *list, int *ret) {
	SignalGuard sguard;

	managarm::posix::GetGroupsRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_size(size);

	auto [offer, send_req, recv_resp] = exchangeMsgsSync(
	    getPosixLane(),
	    helix_ng::offer(
	        helix_ng::want_lane,
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline()
	    )
	);

	HEL_CHECK(offer.error());
	auto conversation = offer.descriptor();
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	managarm::posix::GetGroupsResponse resp(getSysdepsAllocator());
	resp.ParseFromArray(recv_resp.data(), recv_resp.length());

	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	auto [recv_list] = exchangeMsgsSync(
		conversation.getHandle(), helix_ng::recvBuffer(list, sizeof(*list) * resp.entries())
	);
	HEL_CHECK(recv_list.error());

	*ret = resp.entries();
	return 0;
}

int Sysdeps<Setxattr>::operator()(const char *, const char *, const void *, size_t, int) {
	return ENOTSUP;
}

int Sysdeps<Lsetxattr>::operator()(const char *, const char *, const void *, size_t, int) {
	return ENOTSUP;
}

int Sysdeps<Fsetxattr>::operator()(int, const char *, const void *, size_t, int) { return ENOTSUP; }

int Sysdeps<Getxattr>::operator()(const char *, const char *, void *, size_t, ssize_t *) {
	return ENOTSUP;
}

int Sysdeps<Lgetxattr>::operator()(const char *, const char *, void *, size_t, ssize_t *) {
	return ENOTSUP;
}

int Sysdeps<Fgetxattr>::operator()(int, const char *, void *, size_t, ssize_t *) { return ENOTSUP; }

int Sysdeps<Listxattr>::operator()(const char *, char *, size_t, ssize_t *) {
	// Valid return if the underlying filesystem does not support xattrs, or if they are disabled.
	// As we don't implement them at all, we return ENOTSUP.
	return ENOTSUP;
}

int Sysdeps<Llistxattr>::operator()(const char *, char *, size_t, ssize_t *) { return ENOTSUP; }

int Sysdeps<Flistxattr>::operator()(int, char *, size_t, ssize_t *) { return ENOTSUP; }

int Sysdeps<Removexattr>::operator()(const char *, const char *) { return ENOTSUP; }

int Sysdeps<Lremovexattr>::operator()(const char *, const char *) { return ENOTSUP; }

int Sysdeps<Fremovexattr>::operator()(int, const char *) { return ENOTSUP; }

} // namespace mlibc
