#pragma once

#include <drm/drm.h>
#include <errno.h>
#include <string.h>

#include <bits/ensure.h>
#include <frg/expected.hpp>
#include <frg/utility.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/posix-pipe.hpp>

#include <fs.frigg_bragi.hpp>

namespace mlibc {

// Userspace may have been built against an older or newer version of a struct;
// missing fields read as zero (this matches what Linux does).
template <typename T>
T loadArg(unsigned long request, void *arg) {
	T value{};
	memcpy(&value, arg, frg::min(sizeof(T), static_cast<size_t>(_IOC_SIZE(request))));
	return value;
}

template <typename T>
void storeArg(unsigned long request, void *arg, const T &value) {
	memcpy(arg, &value, frg::min(sizeof(T), static_cast<size_t>(_IOC_SIZE(request))));
}

// Sends a request and parses the head of the reply into resp. Returns the conversation
// (for transfers that follow the reply) or ENOTTY if the server does not support the request.
template <typename Request, typename Reply>
frg::expected<int, helix::UniqueDescriptor> exchangeRequest(
    HelHandle handle, Request &req, Reply &resp
) CAP_REQUIRES(sysdepAllocatorCapability) {
	managarm::fs::IoctlRequest<SysdepsAllocator> ioctl_req(getSysdepsAllocator());

	auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::want_lane,
	        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	if (dismissed(send_ioctl_req, send_req, recv_resp))
		return ENOTTY;
	HEL_CHECK(send_ioctl_req.error());
	HEL_CHECK(send_req.error());
	HEL_CHECK(recv_resp.error());

	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	return offer.descriptor();
}

// Like exchangeRequest(), but sends a buffer after the request.
template <typename Request, typename Reply>
int exchangeRequestWithBuffer(
    HelHandle handle, Request &req, Reply &resp, const void *data, size_t size
) CAP_REQUIRES(sysdepAllocatorCapability) {
	managarm::fs::IoctlRequest<SysdepsAllocator> ioctl_req(getSysdepsAllocator());

	auto [offer, send_ioctl_req, send_req, send_data, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::sendBuffer(data, size),
	        helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	if (dismissed(send_ioctl_req, send_req, send_data, recv_resp))
		return ENOTTY;
	HEL_CHECK(send_ioctl_req.error());
	HEL_CHECK(send_req.error());
	// The server rejects buffers that it does not accept by receiving zero bytes.
	if (send_data.error() != kHelErrBufferTooSmall)
		HEL_CHECK(send_data.error());
	HEL_CHECK(recv_resp.error());

	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	return 0;
}

} // namespace mlibc
