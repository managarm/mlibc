#include <errno.h>
#include <string.h>
#include <sys/mount.h>

#include <bits/ensure.h>
#include <bits/errors.hpp>
#include <bragi/helpers-frigg.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/posix-pipe.hpp>
#include <posix.frigg_bragi.hpp>

namespace mlibc {

int Sysdeps<Mount>::operator()(const char *source, const char *target, const char *fstype, unsigned long flags, const void *data) {
	// Legacy unused magic value that some programs might pass.
	if((flags & MS_MGC_MSK) == MS_MGC_VAL)
		flags &= ~static_cast<unsigned long>(MS_MGC_MSK);

	SignalGuard sguard;

	const char *mountData = static_cast<const char *>(data);

	managarm::posix::MountRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_flags(flags);
	req.set_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), source ? source : ""));
	req.set_target_path(frg::string<SysdepsAllocator>(getSysdepsAllocator(), target ? target : ""));
	req.set_fs_type(frg::string<SysdepsAllocator>(getSysdepsAllocator(), fstype ? fstype : ""));
	req.set_mount_data(frg::string<SysdepsAllocator>(getSysdepsAllocator(), mountData ? mountData : ""));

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

	auto resp =
	    *bragi::parse_head_only<managarm::posix::MountResponse>(recv_resp, getSysdepsAllocator());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

int Sysdeps<Swapon>::operator()(const char *path, int flags) {
	SignalGuard sguard;

	managarm::posix::SwaponRequest<SysdepsAllocator> req(getSysdepsAllocator());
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

	auto resp =
	    *bragi::parse_head_only<managarm::posix::SwaponResponse>(recv_resp, getSysdepsAllocator());
	if (resp.error() != managarm::posix::Errors::SUCCESS)
		return resp.error() | toErrno;

	return 0;
}

} // namespace mlibc
