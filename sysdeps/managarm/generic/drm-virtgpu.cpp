#include <drm/drm.h>
#include <drm/virtgpu_drm.h>
#include <string.h>

#include <bits/ensure.h>
#include <bits/errors.hpp>
#include <frg/expected.hpp>
#include <frg/utility.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/posix-pipe.hpp>

#include <fs.frigg_bragi.hpp>

namespace mlibc {

namespace {

// The virtgpu_drm.h of libdrm-headers predates some fields of the following structs
// (and some ioctls altogether). These mirror the current Linux uAPI (which only ever appends fields).

constexpr unsigned int virtgpuResourceCreateBlob = 0x0a;
constexpr unsigned int virtgpuContextInit = 0x0b;

struct VirtgpuResourceInfo {
	uint32_t bo_handle;
	uint32_t res_handle;
	uint32_t size;
	uint32_t blob_mem;
};

struct VirtgpuExecbuffer {
	uint32_t flags;
	uint32_t size;
	uint64_t command;
	uint64_t bo_handles;
	uint32_t num_bo_handles;
	int32_t fence_fd;
	uint32_t ring_idx;
	uint32_t syncobj_stride;
	uint32_t num_in_syncobjs;
	uint32_t num_out_syncobjs;
	uint64_t in_syncobjs;
	uint64_t out_syncobjs;
};

struct VirtgpuExecbufferSyncobj {
	uint32_t handle;
	uint32_t flags;
	uint64_t point;
};

struct VirtgpuResourceCreateBlob {
	uint32_t blob_mem;
	uint32_t blob_flags;
	uint32_t bo_handle;
	uint32_t res_handle;
	uint64_t size;
	uint32_t pad;
	uint32_t cmd_size;
	uint64_t cmd;
	uint64_t blob_id;
};

struct VirtgpuContextSetParam {
	uint64_t param;
	uint64_t value;
};

struct VirtgpuContextInit {
	uint32_t num_params;
	uint32_t pad;
	uint64_t ctx_set_params;
};

// Layout of both drm_virtgpu_3d_transfer_to_host and drm_virtgpu_3d_transfer_from_host.
struct VirtgpuTransfer {
	uint32_t bo_handle;
	drm_virtgpu_3d_box box;
	uint32_t level;
	uint32_t offset;
	uint32_t stride;
	uint32_t layer_stride;
};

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

} // namespace

int ioctl_drm_virtgpu(unsigned long request, void *arg, int *result, HelHandle handle)
    CAP_REQUIRES(sysdepAllocatorCapability) {
	switch (_IOC_NR(request) - DRM_COMMAND_BASE) {
		case DRM_VIRTGPU_GETPARAM: {
			auto param = loadArg<drm_virtgpu_getparam>(request, arg);

			managarm::fs::DrmVirtgpuGetParamRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_param(param.param);

			managarm::fs::DrmVirtgpuGetParamReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			// Like Linux, we only write an int (even though the field is 64-bit wide).
			*reinterpret_cast<int *>(param.value) = resp.value();
			*result = 0;
			return 0;
		}
		case DRM_VIRTGPU_GET_CAPS: {
			auto param = loadArg<drm_virtgpu_get_caps>(request, arg);

			managarm::fs::DrmVirtgpuGetCapsRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_cap_set_id(param.cap_set_id);
			req.set_cap_set_ver(param.cap_set_ver);
			req.set_size(param.size);

			managarm::fs::DrmVirtgpuGetCapsReply<SysdepsAllocator> resp(getSysdepsAllocator());
			auto conversation = exchangeRequest(handle, req, resp);
			if (!conversation)
				return conversation.error();

			auto [recv_data] = exchangeMsgsSync(
			    conversation.value().getHandle(),
			    helix_ng::recvBuffer(
			        reinterpret_cast<void *>(param.addr), frg::min(param.size, resp.size())
			    )
			);
			HEL_CHECK(recv_data.error());

			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			*result = 0;
			return 0;
		}
		case DRM_VIRTGPU_RESOURCE_CREATE: {
			auto param = loadArg<drm_virtgpu_resource_create>(request, arg);

			managarm::fs::DrmVirtgpuResourceCreateRequest<SysdepsAllocator> req(
			    getSysdepsAllocator()
			);
			req.set_target(param.target);
			req.set_format(param.format);
			req.set_bind(param.bind);
			req.set_width(param.width);
			req.set_height(param.height);
			req.set_depth(param.depth);
			req.set_array_size(param.array_size);
			req.set_last_level(param.last_level);
			req.set_nr_samples(param.nr_samples);
			req.set_flags(param.flags);
			req.set_size(param.size);

			managarm::fs::DrmVirtgpuResourceCreateReply<SysdepsAllocator> resp(
			    getSysdepsAllocator()
			);
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.bo_handle = resp.bo_handle();
			param.res_handle = resp.res_handle();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case DRM_VIRTGPU_RESOURCE_INFO: {
			auto param = loadArg<VirtgpuResourceInfo>(request, arg);

			managarm::fs::DrmVirtgpuResourceInfoRequest<SysdepsAllocator> req(
			    getSysdepsAllocator()
			);
			req.set_bo_handle(param.bo_handle);

			managarm::fs::DrmVirtgpuResourceInfoReply<SysdepsAllocator> resp(getSysdepsAllocator()
			);
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.res_handle = resp.res_handle();
			param.size = resp.size();
			param.blob_mem = resp.blob_mem();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case DRM_VIRTGPU_MAP: {
			auto param = loadArg<drm_virtgpu_map>(request, arg);

			managarm::fs::DrmVirtgpuMapRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_handle(param.handle);

			managarm::fs::DrmVirtgpuMapReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.offset = resp.offset();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case DRM_VIRTGPU_EXECBUFFER: {
			auto param = loadArg<VirtgpuExecbuffer>(request, arg);

			managarm::fs::DrmVirtgpuExecbufferRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(param.flags);
			req.set_size(param.size);
			req.set_num_bo_handles(param.num_bo_handles);
			req.set_ring_idx(param.ring_idx);
			req.set_num_in_syncobjs(param.num_in_syncobjs);
			req.set_num_out_syncobjs(param.num_out_syncobjs);

			// The server receives syncobjs as VirtgpuExecbufferSyncobj, whatever stride userspace
			// uses (like Linux, missing fields read as zero).
			auto load_syncobjs = [&](uint64_t ptr, uint32_t count
			                     ) CAP_REQUIRES(sysdepAllocatorCapability) {
				frg::vector<VirtgpuExecbufferSyncobj, SysdepsAllocator> syncobjs{getSysdepsAllocator(
				)};
				syncobjs.resize(count);
				for (uint32_t i = 0; i < count; i++)
					memcpy(
					    &syncobjs[i],
					    reinterpret_cast<char *>(ptr) + size_t{i} * param.syncobj_stride,
					    frg::min(sizeof(VirtgpuExecbufferSyncobj), size_t{param.syncobj_stride})
					);
				return syncobjs;
			};
			auto in_syncobjs = load_syncobjs(param.in_syncobjs, param.num_in_syncobjs);
			auto out_syncobjs = load_syncobjs(param.out_syncobjs, param.num_out_syncobjs);

			// The server identifies the in-fence by the credentials of its fd.
			HelHandle in_fence_handle = kHelThisThread;
			if (param.flags & VIRTGPU_EXECBUF_FENCE_FD_IN) {
				in_fence_handle = getHandleForFd(param.fence_fd);
				if (!in_fence_handle)
					return EINVAL;
			}

			managarm::fs::IoctlRequest<SysdepsAllocator> ioctl_req(getSysdepsAllocator());

			// Our credentials let the server install the out-fence fd.
			auto [offer,
			      send_ioctl_req,
			      send_req,
			      send_command,
			      send_handles,
			      send_in_syncobjs,
			      send_out_syncobjs,
			      send_creds,
			      send_in_fence_creds,
			      recv_resp] =
			    exchangeMsgsSync(
			        handle,
			        helix_ng::offer(
			            helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			            helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			            helix_ng::sendBuffer(reinterpret_cast<void *>(param.command), param.size),
			            helix_ng::sendBuffer(
			                reinterpret_cast<void *>(param.bo_handles),
			                param.num_bo_handles * sizeof(uint32_t)
			            ),
			            helix_ng::sendBuffer(
			                in_syncobjs.data(), in_syncobjs.size() * sizeof(VirtgpuExecbufferSyncobj)
			            ),
			            helix_ng::sendBuffer(
			                out_syncobjs.data(),
			                out_syncobjs.size() * sizeof(VirtgpuExecbufferSyncobj)
			            ),
			            helix_ng::imbueCredentials(),
			            helix_ng::imbueCredentials(in_fence_handle),
			            helix_ng::recvInline()
			        )
			    );
			HEL_CHECK(offer.error());
			if (dismissed(
			        send_ioctl_req,
			        send_req,
			        send_command,
			        send_handles,
			        send_in_syncobjs,
			        send_out_syncobjs,
			        send_creds,
			        send_in_fence_creds,
			        recv_resp
			    ))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			// The server rejects buffers that it does not accept by receiving zero bytes.
			if (send_command.error() != kHelErrBufferTooSmall)
				HEL_CHECK(send_command.error());
			if (send_handles.error() != kHelErrBufferTooSmall)
				HEL_CHECK(send_handles.error());
			if (send_in_syncobjs.error() != kHelErrBufferTooSmall)
				HEL_CHECK(send_in_syncobjs.error());
			if (send_out_syncobjs.error() != kHelErrBufferTooSmall)
				HEL_CHECK(send_out_syncobjs.error());
			HEL_CHECK(send_creds.error());
			HEL_CHECK(send_in_fence_creds.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmVirtgpuExecbufferReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			if (param.flags & VIRTGPU_EXECBUF_FENCE_FD_OUT) {
				param.fence_fd = resp.fence_fd();
				storeArg(request, arg, param);
			}
			*result = 0;
			return 0;
		}
		case DRM_VIRTGPU_TRANSFER_FROM_HOST:
		case DRM_VIRTGPU_TRANSFER_TO_HOST: {
			auto param = loadArg<VirtgpuTransfer>(request, arg);

			managarm::fs::DrmVirtgpuTransferRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_to_host(_IOC_NR(request) - DRM_COMMAND_BASE == DRM_VIRTGPU_TRANSFER_TO_HOST);
			req.set_bo_handle(param.bo_handle);
			req.set_box_x(param.box.x);
			req.set_box_y(param.box.y);
			req.set_box_z(param.box.z);
			req.set_box_w(param.box.w);
			req.set_box_h(param.box.h);
			req.set_box_d(param.box.d);
			req.set_level(param.level);
			req.set_offset(param.offset);
			req.set_stride(param.stride);
			req.set_layer_stride(param.layer_stride);

			managarm::fs::DrmVirtgpuTransferReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			*result = 0;
			return 0;
		}
		case virtgpuResourceCreateBlob: {
			auto param = loadArg<VirtgpuResourceCreateBlob>(request, arg);

			managarm::fs::DrmVirtgpuResourceCreateBlobRequest<SysdepsAllocator> req(
			    getSysdepsAllocator()
			);
			req.set_blob_mem(param.blob_mem);
			req.set_blob_flags(param.blob_flags);
			req.set_size(param.size);
			req.set_cmd_size(param.cmd_size);
			req.set_blob_id(param.blob_id);

			managarm::fs::DrmVirtgpuResourceCreateBlobReply<SysdepsAllocator> resp(
			    getSysdepsAllocator()
			);
			if (auto e = exchangeRequestWithBuffer(
			        handle, req, resp, reinterpret_cast<void *>(param.cmd), param.cmd_size
			    ))
				return e;
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.bo_handle = resp.bo_handle();
			param.res_handle = resp.res_handle();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case virtgpuContextInit: {
			auto param = loadArg<VirtgpuContextInit>(request, arg);

			managarm::fs::DrmVirtgpuContextInitRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_num_params(param.num_params);

			managarm::fs::DrmVirtgpuContextInitReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto e = exchangeRequestWithBuffer(
			        handle,
			        req,
			        resp,
			        reinterpret_cast<void *>(param.ctx_set_params),
			        size_t{param.num_params} * sizeof(VirtgpuContextSetParam)
			    ))
				return e;
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			*result = 0;
			return 0;
		}
		case DRM_VIRTGPU_WAIT: {
			auto param = loadArg<drm_virtgpu_3d_wait>(request, arg);

			managarm::fs::DrmVirtgpuWaitRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_handle(param.handle);
			req.set_flags(param.flags);

			managarm::fs::DrmVirtgpuWaitReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			*result = 0;
			return 0;
		}
	}

	mlibc::infoLogger() << "mlibc: Unexpected virtgpu DRM ioctl with number: 0x"
	                    << frg::hex_fmt(_IOC_NR(request))
	                    << " (raw request: " << frg::hex_fmt(request) << ")" << frg::endlog;
	return EINVAL;
}

} // namespace mlibc
