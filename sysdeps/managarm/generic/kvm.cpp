#include <linux/kvm.h>

#include <bits/ensure.h>
#include <bits/errors.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/posix-pipe.hpp>

#include <fs.frigg_bragi.hpp>

namespace mlibc {

namespace {

template <typename Request>
int kvmRequest(
    HelHandle handle, Request &req, uint64_t *value, bool imbueCreds = false
) CAP_REQUIRES(sysdepAllocatorCapability) {
	managarm::fs::IoctlRequest<SysdepsAllocator> ioctlReq(getSysdepsAllocator());
	managarm::fs::KvmResponse<SysdepsAllocator> resp(getSysdepsAllocator());

	if (imbueCreds) {
		auto [offer, sendIoctlReq, sendReq, sendCreds, recvResp] = exchangeMsgsSync(
		    handle,
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(ioctlReq, getSysdepsAllocator()),
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
		        helix_ng::imbueCredentials(),
		        helix_ng::recvInline()
		    )
		);
		HEL_CHECK(offer.error());
		if (dismissed(sendIoctlReq, sendReq, sendCreds, recvResp))
			return ENOTTY;
		HEL_CHECK(sendIoctlReq.error());
		HEL_CHECK(sendReq.error());
		HEL_CHECK(sendCreds.error());
		HEL_CHECK(recvResp.error());
		resp.ParseFromArray(recvResp.data(), recvResp.length());
	} else {
		auto [offer, sendIoctlReq, sendReq, recvResp] = exchangeMsgsSync(
		    handle,
		    helix_ng::offer(
		        helix_ng::sendBragiHeadOnly(ioctlReq, getSysdepsAllocator()),
		        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
		        helix_ng::recvInline()
		    )
		);
		HEL_CHECK(offer.error());
		if (dismissed(sendIoctlReq, sendReq, recvResp))
			return ENOTTY;
		HEL_CHECK(sendIoctlReq.error());
		HEL_CHECK(sendReq.error());
		HEL_CHECK(recvResp.error());
		resp.ParseFromArray(recvResp.data(), recvResp.length());
	}

	*value = resp.value();
	return resp.error() | toErrno;
}

template <typename Request>
int kvmRequestWithData(HelHandle handle, Request &req, const void *data, size_t size) CAP_REQUIRES(
    sysdepAllocatorCapability
) {
	managarm::fs::IoctlRequest<SysdepsAllocator> ioctlReq(getSysdepsAllocator());

	auto [offer, sendIoctlReq, sendReq, sendData, recvResp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(ioctlReq, getSysdepsAllocator()),
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::sendBuffer(data, size),
	        helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	if (dismissed(sendIoctlReq, sendReq, sendData, recvResp))
		return ENOTTY;
	HEL_CHECK(sendIoctlReq.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(sendData.error());
	HEL_CHECK(recvResp.error());

	managarm::fs::KvmResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	return resp.error() | toErrno;
}

template <typename Request>
int kvmRequestReturningData(HelHandle handle, Request &req, void *data, size_t size) CAP_REQUIRES(
    sysdepAllocatorCapability
) {
	managarm::fs::IoctlRequest<SysdepsAllocator> ioctlReq(getSysdepsAllocator());

	auto [offer, sendIoctlReq, sendReq, recvResp, recvData] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(ioctlReq, getSysdepsAllocator()),
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline(),
	        helix_ng::recvBuffer(data, size)
	    )
	);
	HEL_CHECK(offer.error());
	if (dismissed(sendIoctlReq, sendReq, recvResp, recvData))
		return ENOTTY;
	HEL_CHECK(sendIoctlReq.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::fs::KvmResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	// On failure, the server only sends the response.
	if (int e = resp.error() | toErrno; e)
		return e;
	HEL_CHECK(recvData.error());
	__ensure(recvData.actualLength() == size);
	return 0;
}

int getVcpuState(
    HelHandle handle, managarm::fs::KvmVcpuState state, void *data, size_t size
) CAP_REQUIRES(sysdepAllocatorCapability) {
	managarm::fs::KvmGetVcpuStateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_state(state);
	return kvmRequestReturningData(handle, req, data, size);
}

int setVcpuState(
    HelHandle handle, managarm::fs::KvmVcpuState state, const void *data, size_t size
) CAP_REQUIRES(sysdepAllocatorCapability) {
	managarm::fs::KvmSetVcpuStateRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_state(state);
	return kvmRequestWithData(handle, req, data, size);
}

int kvmRun(HelHandle handle) CAP_REQUIRES(sysdepAllocatorCapability) {
	managarm::fs::IoctlRequest<SysdepsAllocator> ioctlReq(getSysdepsAllocator());
	managarm::fs::KvmRunRequest<SysdepsAllocator> req(getSysdepsAllocator());
	req.set_cancellation_id(allocateCancellationId());

	auto [offer, sendIoctlReq, sendReq, recvResp] = exchangeMsgsSyncCancelViaLane(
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
	        helix_ng::sendBragiHeadOnly(ioctlReq, getSysdepsAllocator()),
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	if (dismissed(sendIoctlReq, sendReq, recvResp))
		return ENOTTY;
	HEL_CHECK(sendIoctlReq.error());
	HEL_CHECK(sendReq.error());
	HEL_CHECK(recvResp.error());

	managarm::fs::KvmResponse<SysdepsAllocator> resp(getSysdepsAllocator());
	resp.ParseFromArray(recvResp.data(), recvResp.length());
	return resp.error() | toErrno;
}

} // namespace

int ioctl_kvm(int fd, unsigned long request, void *arg, int *result, HelHandle handle) CAP_REQUIRES(
    sysdepAllocatorCapability
) {
	(void)fd;

	uint64_t value = 0;
	switch (request) {
		case KVM_GET_API_VERSION: {
			managarm::fs::KvmGetApiVersionRequest<SysdepsAllocator> req(getSysdepsAllocator());
			if (int e = kvmRequest(handle, req, &value); e)
				return e;
			*result = value;
			return 0;
		}
		case KVM_CHECK_EXTENSION: {
			managarm::fs::KvmCheckExtensionRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_extension(reinterpret_cast<uintptr_t>(arg));
			if (int e = kvmRequest(handle, req, &value); e)
				return e;
			*result = value;
			return 0;
		}
		case KVM_CREATE_VM: {
			managarm::fs::KvmCreateVmRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_machine_type(reinterpret_cast<uintptr_t>(arg));
			if (int e = kvmRequest(handle, req, &value, true); e)
				return e;
			*result = value;
			return 0;
		}
		case KVM_GET_VCPU_MMAP_SIZE: {
			managarm::fs::KvmGetVcpuMmapSizeRequest<SysdepsAllocator> req(getSysdepsAllocator());
			if (int e = kvmRequest(handle, req, &value); e)
				return e;
			*result = value;
			return 0;
		}
		case KVM_ENABLE_CAP: {
			auto cap = static_cast<const kvm_enable_cap *>(arg);
			managarm::fs::KvmEnableCapRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_cap(cap->cap);
			req.set_flags(cap->flags);
			if (int e = kvmRequest(handle, req, &value); e)
				return e;
			*result = 0;
			return 0;
		}
		case KVM_SET_USER_MEMORY_REGION: {
			auto region = static_cast<const kvm_userspace_memory_region *>(arg);
			managarm::fs::KvmSetUserMemoryRegionRequest<SysdepsAllocator> req(
			    getSysdepsAllocator()
			);
			req.set_slot(region->slot);
			req.set_flags(region->flags);
			req.set_guest_phys_addr(region->guest_phys_addr);
			req.set_memory_size(region->memory_size);
			req.set_userspace_addr(region->userspace_addr);
			if (int e = kvmRequest(handle, req, &value, true); e)
				return e;
			*result = 0;
			return 0;
		}
		case KVM_CREATE_VCPU: {
			managarm::fs::KvmCreateVcpuRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_vcpu_id(reinterpret_cast<uintptr_t>(arg));
			if (int e = kvmRequest(handle, req, &value, true); e)
				return e;
			*result = value;
			return 0;
		}
		case KVM_GET_REGS:
			*result = 0;
			return getVcpuState(handle, managarm::fs::KvmVcpuState::REGS, arg, sizeof(kvm_regs));
		case KVM_SET_REGS:
			*result = 0;
			return setVcpuState(handle, managarm::fs::KvmVcpuState::REGS, arg, sizeof(kvm_regs));
		case KVM_GET_SREGS:
			*result = 0;
			return getVcpuState(handle, managarm::fs::KvmVcpuState::SREGS, arg, sizeof(kvm_sregs));
		case KVM_SET_SREGS:
			*result = 0;
			return setVcpuState(handle, managarm::fs::KvmVcpuState::SREGS, arg, sizeof(kvm_sregs));
		case KVM_RUN:
			*result = 0;
			return kvmRun(handle);
	}

	mlibc::infoLogger() << "mlibc: Unexpected KVM ioctl with number: 0x"
	                    << frg::hex_fmt(_IOC_NR(request))
	                    << " (raw request: " << frg::hex_fmt(request) << ")" << frg::endlog;
	return ENOTTY;
}

} // namespace mlibc
