#include <drm/drm.h>
#include <string.h>

#include <bits/ensure.h>
#include <bits/errors.hpp>
#include <frg/vector.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/drm-ioctl.hpp>
#include <mlibc/posix-pipe.hpp>

#include <fs.frigg_bragi.hpp>

namespace mlibc {

namespace {

// The libdrm-headers do not have an xe_drm.h. These mirror the structs of the Linux uAPI.

enum class XeIoctl : unsigned int {
	deviceQuery = 0x00,
	gemCreate = 0x01,
	gemMmapOffset = 0x02,
	vmCreate = 0x03,
	vmDestroy = 0x04,
	vmBind = 0x05,
	execQueueCreate = 0x06,
	execQueueDestroy = 0x07,
	execQueueGetProperty = 0x08,
	exec = 0x09,
};

struct XeUserExtension {
	uint64_t next_extension;
	uint32_t name;
	uint32_t pad;
};

struct XeExtSetProperty {
	XeUserExtension base;
	uint32_t property;
	uint32_t pad;
	uint64_t value;
	uint64_t reserved[2];
};

struct XeEngineClassInstance {
	uint16_t engine_class;
	uint16_t engine_instance;
	uint16_t gt_id;
	uint16_t pad;
};

struct XeDeviceQuery {
	uint64_t extensions;
	uint32_t query;
	uint32_t size;
	uint64_t data;
	uint64_t reserved[2];
};

struct XeGemCreate {
	uint64_t extensions;
	uint64_t size;
	uint32_t placement;
	uint32_t flags;
	uint32_t vm_id;
	uint32_t handle;
	uint16_t cpu_caching;
	uint16_t pad[3];
	uint64_t reserved[2];
};

struct XeGemMmapOffset {
	uint64_t extensions;
	uint32_t handle;
	uint32_t flags;
	uint64_t offset;
	uint64_t reserved[2];
};

struct XeVmCreate {
	uint64_t extensions;
	uint32_t flags;
	uint32_t vm_id;
	uint64_t reserved[2];
};

struct XeVmDestroy {
	uint32_t vm_id;
	uint32_t pad;
	uint64_t reserved[2];
};

struct XeVmBindOp {
	uint64_t extensions;
	uint32_t obj;
	uint16_t pat_index;
	uint16_t pad;
	uint64_t obj_offset;
	uint64_t range;
	uint64_t addr;
	uint32_t op;
	uint32_t flags;
	uint32_t prefetch_mem_region_instance;
	uint32_t pad2;
	uint64_t reserved[3];
};

struct XeVmBind {
	uint64_t extensions;
	uint32_t vm_id;
	uint32_t exec_queue_id;
	uint32_t pad;
	uint32_t num_binds;
	union {
		XeVmBindOp bind;
		uint64_t vector_of_binds;
	};
	uint32_t pad2;
	uint32_t num_syncs;
	uint64_t syncs;
	uint64_t reserved[2];
};

struct XeExecQueueCreate {
	uint64_t extensions;
	uint16_t width;
	uint16_t num_placements;
	uint32_t vm_id;
	uint32_t flags;
	uint32_t exec_queue_id;
	uint64_t instances;
	uint64_t reserved[2];
};

struct XeExecQueueDestroy {
	uint32_t exec_queue_id;
	uint32_t pad;
	uint64_t reserved[2];
};

struct XeExecQueueGetProperty {
	uint64_t extensions;
	uint32_t exec_queue_id;
	uint32_t property;
	uint64_t value;
	uint64_t reserved[2];
};

struct XeSync {
	uint64_t extensions;
	uint32_t type;
	uint32_t flags;
	uint64_t addr;
	uint64_t timeline_value;
	uint64_t reserved[2];
};

struct XeExec {
	uint64_t extensions;
	uint32_t exec_queue_id;
	uint32_t num_syncs;
	uint64_t syncs;
	uint64_t address;
	uint16_t num_batch_buffer;
	uint16_t pad[3];
	uint64_t reserved[2];
};

// The size is part of the number of an ioctl.
static_assert(sizeof(XeExtSetProperty) == 48);
static_assert(sizeof(XeDeviceQuery) == 40);
static_assert(sizeof(XeGemCreate) == 56);
static_assert(sizeof(XeGemMmapOffset) == 40);
static_assert(sizeof(XeVmCreate) == 32);
static_assert(sizeof(XeVmDestroy) == 24);
static_assert(sizeof(XeVmBindOp) == 80);
static_assert(sizeof(XeVmBind) == 136);
static_assert(sizeof(XeExecQueueCreate) == 48);
static_assert(sizeof(XeExecQueueDestroy) == 24);
static_assert(sizeof(XeExecQueueGetProperty) == 40);
static_assert(sizeof(XeSync) == 48);
static_assert(sizeof(XeExec) == 56);

using PropertyVector = frg::vector<XeExtSetProperty, SysdepsAllocator>;

// Collects a chain of extensions, all of which set a property, into properties.
int loadProperties(uint64_t extensions, PropertyVector &properties) {
	constexpr uint32_t setProperty = 0;
	// Like Linux.
	constexpr size_t maxExtensions = 16;

	while (extensions) {
		if (properties.size() == maxExtensions)
			return E2BIG;
		XeExtSetProperty property;
		memcpy(&property, reinterpret_cast<void *>(extensions), sizeof(XeUserExtension));
		if (property.base.name != setProperty)
			return EINVAL;
		memcpy(&property, reinterpret_cast<void *>(extensions), sizeof(XeExtSetProperty));
		properties.push_back(property);
		extensions = property.base.next_extension;
	}
	return 0;
}

// Like exchangeRequestWithBuffer(), but with two buffers.
template <typename Request, typename Reply>
int exchangeRequestWithBuffers(
    HelHandle handle,
    Request &req,
    Reply &resp,
    const void *first,
    size_t firstSize,
    const void *second,
    size_t secondSize
) CAP_REQUIRES(sysdepAllocatorCapability) {
	managarm::fs::IoctlRequest<SysdepsAllocator> ioctl_req(getSysdepsAllocator());

	auto [offer, send_ioctl_req, send_req, send_first, send_second, recv_resp] = exchangeMsgsSync(
	    handle,
	    helix_ng::offer(
	        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
	        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
	        helix_ng::sendBuffer(first, firstSize),
	        helix_ng::sendBuffer(second, secondSize),
	        helix_ng::recvInline()
	    )
	);
	HEL_CHECK(offer.error());
	if (dismissed(send_ioctl_req, send_req, send_first, send_second, recv_resp))
		return ENOTTY;
	HEL_CHECK(send_ioctl_req.error());
	HEL_CHECK(send_req.error());
	// The server rejects buffers that it does not accept by receiving zero bytes.
	if (send_first.error() != kHelErrBufferTooSmall)
		HEL_CHECK(send_first.error());
	if (send_second.error() != kHelErrBufferTooSmall)
		HEL_CHECK(send_second.error());
	HEL_CHECK(recv_resp.error());

	resp.ParseFromArray(recv_resp.data(), recv_resp.length());
	return 0;
}

} // namespace

int ioctl_drm_xe(unsigned long request, void *arg, int *result, HelHandle handle) CAP_REQUIRES(
    sysdepAllocatorCapability
) {
	switch (static_cast<XeIoctl>(_IOC_NR(request) - DRM_COMMAND_BASE)) {
		case XeIoctl::deviceQuery: {
			auto param = loadArg<XeDeviceQuery>(request, arg);
			if (param.extensions)
				return EINVAL;

			managarm::fs::DrmXeDeviceQueryRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_query(param.query);
			req.set_size(param.size);

			managarm::fs::IoctlRequest<SysdepsAllocator> ioctl_req(getSysdepsAllocator());

			auto [offer, send_ioctl_req, send_req, send_data, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::want_lane,
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			        helix_ng::sendBuffer(reinterpret_cast<void *>(param.data), param.size),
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

			managarm::fs::DrmXeDeviceQueryReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			auto [recv_data] = exchangeMsgsSync(
			    offer.descriptor().getHandle(),
			    helix_ng::recvBuffer(reinterpret_cast<void *>(param.data), param.size)
			);
			HEL_CHECK(recv_data.error());

			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			param.size = resp.size();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case XeIoctl::gemCreate: {
			auto param = loadArg<XeGemCreate>(request, arg);

			PropertyVector properties{getSysdepsAllocator()};
			if (auto e = loadProperties(param.extensions, properties))
				return e;

			managarm::fs::DrmXeGemCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_size(param.size);
			req.set_placement(param.placement);
			req.set_flags(param.flags);
			req.set_vm_id(param.vm_id);
			req.set_cpu_caching(param.cpu_caching);
			req.set_num_properties(properties.size());

			managarm::fs::DrmXeGemCreateReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto e = exchangeRequestWithBuffer(
			        handle,
			        req,
			        resp,
			        properties.data(),
			        properties.size() * sizeof(XeExtSetProperty)
			    ))
				return e;
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.handle = resp.handle();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case XeIoctl::gemMmapOffset: {
			auto param = loadArg<XeGemMmapOffset>(request, arg);
			if (param.extensions)
				return EINVAL;

			managarm::fs::DrmXeGemMmapOffsetRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_handle(param.handle);
			req.set_flags(param.flags);

			managarm::fs::DrmXeGemMmapOffsetReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.offset = resp.offset();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case XeIoctl::vmCreate: {
			auto param = loadArg<XeVmCreate>(request, arg);
			if (param.extensions)
				return EINVAL;

			managarm::fs::DrmXeVmCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(param.flags);

			managarm::fs::DrmXeVmCreateReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.vm_id = resp.vm_id();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case XeIoctl::vmDestroy: {
			auto param = loadArg<XeVmDestroy>(request, arg);

			managarm::fs::DrmXeVmDestroyRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_vm_id(param.vm_id);

			managarm::fs::DrmXeVmDestroyReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			*result = 0;
			return 0;
		}
		case XeIoctl::vmBind: {
			auto param = loadArg<XeVmBind>(request, arg);
			if (param.extensions)
				return EINVAL;

			managarm::fs::DrmXeVmBindRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_vm_id(param.vm_id);
			req.set_exec_queue_id(param.exec_queue_id);
			req.set_num_binds(param.num_binds);
			req.set_num_syncs(param.num_syncs);

			auto binds = param.num_binds == 1
			                 ? &param.bind
			                 : reinterpret_cast<XeVmBindOp *>(param.vector_of_binds);
			managarm::fs::DrmXeVmBindReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto e = exchangeRequestWithBuffers(
			        handle,
			        req,
			        resp,
			        binds,
			        size_t{param.num_binds} * sizeof(XeVmBindOp),
			        reinterpret_cast<void *>(param.syncs),
			        size_t{param.num_syncs} * sizeof(XeSync)
			    ))
				return e;
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			*result = 0;
			return 0;
		}
		case XeIoctl::execQueueCreate: {
			auto param = loadArg<XeExecQueueCreate>(request, arg);

			PropertyVector properties{getSysdepsAllocator()};
			if (auto e = loadProperties(param.extensions, properties))
				return e;

			managarm::fs::DrmXeExecQueueCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_width(param.width);
			req.set_num_placements(param.num_placements);
			req.set_vm_id(param.vm_id);
			req.set_flags(param.flags);
			req.set_num_properties(properties.size());

			managarm::fs::DrmXeExecQueueCreateReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto e = exchangeRequestWithBuffers(
			        handle,
			        req,
			        resp,
			        reinterpret_cast<void *>(param.instances),
			        size_t{param.width} * param.num_placements * sizeof(XeEngineClassInstance),
			        properties.data(),
			        properties.size() * sizeof(XeExtSetProperty)
			    ))
				return e;
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.exec_queue_id = resp.exec_queue_id();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case XeIoctl::execQueueDestroy: {
			auto param = loadArg<XeExecQueueDestroy>(request, arg);

			managarm::fs::DrmXeExecQueueDestroyRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_exec_queue_id(param.exec_queue_id);

			managarm::fs::DrmXeExecQueueDestroyReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			*result = 0;
			return 0;
		}
		case XeIoctl::execQueueGetProperty: {
			auto param = loadArg<XeExecQueueGetProperty>(request, arg);
			if (param.extensions)
				return EINVAL;

			managarm::fs::DrmXeExecQueueGetPropertyRequest<SysdepsAllocator> req(
			    getSysdepsAllocator()
			);
			req.set_exec_queue_id(param.exec_queue_id);
			req.set_property(param.property);

			managarm::fs::DrmXeExecQueueGetPropertyReply<SysdepsAllocator> resp(
			    getSysdepsAllocator()
			);
			if (auto conversation = exchangeRequest(handle, req, resp); !conversation)
				return conversation.error();
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param.value = resp.value();
			storeArg(request, arg, param);
			*result = 0;
			return 0;
		}
		case XeIoctl::exec: {
			auto param = loadArg<XeExec>(request, arg);
			if (param.extensions)
				return EINVAL;

			managarm::fs::DrmXeExecRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_exec_queue_id(param.exec_queue_id);
			req.set_num_batch_buffer(param.num_batch_buffer);
			req.set_address(param.address);
			req.set_num_syncs(param.num_syncs);

			managarm::fs::DrmXeExecReply<SysdepsAllocator> resp(getSysdepsAllocator());
			if (auto e = exchangeRequestWithBuffer(
			        handle,
			        req,
			        resp,
			        reinterpret_cast<void *>(param.syncs),
			        size_t{param.num_syncs} * sizeof(XeSync)
			    ))
				return e;
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			*result = 0;
			return 0;
		}
	}

	mlibc::infoLogger() << "mlibc: Unexpected xe DRM ioctl with number: 0x"
	                    << frg::hex_fmt(_IOC_NR(request))
	                    << " (raw request: " << frg::hex_fmt(request) << ")" << frg::endlog;
	return EINVAL;
}

} // namespace mlibc
