#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/virtgpu_drm.h>

#include <bits/ensure.h>
#include <bits/errors.hpp>
#include <bragi/helpers-frigg.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/posix-pipe.hpp>

#include <fs.frigg_bragi.hpp>

namespace mlibc {

namespace {

// Receives the tail of a reply whose head was already received into recvHead.
template <template <typename> typename Reply, typename RecvHead>
Reply<SysdepsAllocator> recvReplyWithTail(HelHandle conversation, RecvHead &recvHead) CAP_REQUIRES(
    sysdepAllocatorCapability
) {
	auto preamble = bragi::read_preamble(recvHead);
	__ensure(!preamble.error());

	frg::vector<uint8_t, SysdepsAllocator> tailBuffer{getSysdepsAllocator()};
	tailBuffer.resize(preamble.tail_size());
	auto [recvTail] = exchangeMsgsSync(
	    conversation, helix_ng::recvBuffer(tailBuffer.data(), tailBuffer.size())
	);
	HEL_CHECK(recvTail.error());

	auto resp = bragi::parse_head_tail<Reply>(recvHead, tailBuffer, getSysdepsAllocator());
	__ensure(resp);
	return std::move(*resp);
}

} // namespace

int ioctl_drm_virtgpu(unsigned long request, void *arg, int *result, HelHandle handle)
    CAP_REQUIRES(sysdepAllocatorCapability);
int ioctl_drm_xe(unsigned long request, void *arg, int *result, HelHandle handle)
    CAP_REQUIRES(sysdepAllocatorCapability);

int ioctl_drm(
    int fd,
    unsigned long request,
    void *arg,
    int *result,
    HelHandle handle,
    uint64_t fdPersonality
) CAP_REQUIRES(sysdepAllocatorCapability) {
	// ioctls above DRM_COMMAND_BASE are overloaded for each driver.
	if (_IOC_NR(request) >= DRM_COMMAND_BASE && _IOC_NR(request) < DRM_COMMAND_END) {
		if (fdPersonality == posix::fdPersonalityDrmVirtgpu)
			return ioctl_drm_virtgpu(request, arg, result, handle);
		if (fdPersonality == posix::fdPersonalityDrmXe)
			return ioctl_drm_xe(request, arg, result, handle);
	}

	managarm::fs::IoctlRequest<SysdepsAllocator> ioctl_req(getSysdepsAllocator());

	switch (request) {
		case DRM_IOCTL_VERSION: {
			auto param = reinterpret_cast<drm_version *>(arg);

			managarm::fs::DrmIoctlVersionRequest<SysdepsAllocator> req(getSysdepsAllocator());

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

			auto resp = recvReplyWithTail<managarm::fs::DrmIoctlVersionReply>(
			    offer.descriptor().getHandle(), recv_resp
			);
			__ensure(resp.error() == managarm::fs::Errors::SUCCESS);

			param->version_major = resp.version_major();
			param->version_minor = resp.version_minor();
			param->version_patchlevel = resp.version_patchlevel();

			if (param->name)
				memcpy(
				    param->name,
				    resp.driver_name().data(),
				    frg::min(param->name_len, resp.driver_name().size())
				);
			if (param->date)
				memcpy(
				    param->date,
				    resp.driver_date().data(),
				    frg::min(param->date_len, resp.driver_date().size())
				);
			if (param->desc)
				memcpy(
				    param->desc,
				    resp.driver_desc().data(),
				    frg::min(param->desc_len, resp.driver_desc().size())
				);

			param->name_len = resp.driver_name().size();
			param->date_len = resp.driver_date().size();
			param->desc_len = resp.driver_desc().size();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_GET_CAP: {
			auto param = reinterpret_cast<drm_get_cap *>(arg);

			managarm::fs::DrmIoctlGetCapRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_capability(param->capability);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlGetCapReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			if (resp.error() == managarm::fs::Errors::ILLEGAL_ARGUMENT) {
				return EINVAL;
			} else {
				__ensure(resp.error() == managarm::fs::Errors::SUCCESS);

				param->value = resp.value();
				*result = 0;
				return 0;
			}
		}
		case DRM_IOCTL_SET_CLIENT_CAP: {
			auto param = reinterpret_cast<drm_set_client_cap *>(arg);
			mlibc::infoLogger() << "\e[35mmlibc: DRM_IOCTL_SET_CLIENT_CAP(" << param->capability
			                    << ") ignores its value\e[39m" << frg::endlog;

			managarm::fs::DrmIoctlSetClientCapRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_capability(param->capability);
			req.set_value(param->value);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlSetClientCapReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			if (resp.error() == managarm::fs::Errors::ILLEGAL_ARGUMENT) {
				return EINVAL;
			} else {
				__ensure(resp.error() == managarm::fs::Errors::SUCCESS);

				*result = 0;
				return 0;
			}
		}
		case DRM_IOCTL_GET_MAGIC: {
			auto param = reinterpret_cast<drm_auth *>(arg);
			mlibc::infoLogger(
			) << "\e[31mmlibc: DRM_IOCTL_GET_MAGIC is not implemented correctly\e[39m"
			  << frg::endlog;
			param->magic = 1;
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_AUTH_MAGIC: {
			mlibc::infoLogger(
			) << "\e[31mmlibc: DRM_IOCTL_AUTH_MAGIC is not implemented correctly\e[39m"
			  << frg::endlog;
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SET_MASTER: {
			mlibc::infoLogger(
			) << "\e[31mmlibc: DRM_IOCTL_SET_MASTER is not implemented correctly\e[39m"
			  << frg::endlog;
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_DROP_MASTER: {
			mlibc::infoLogger(
			) << "\e[31mmlibc: DRM_IOCTL_DROP_MASTER is not implemented correctly\e[39m"
			  << frg::endlog;
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_GETRESOURCES: {
			auto param = reinterpret_cast<drm_mode_card_res *>(arg);

			managarm::fs::DrmIoctlGetResourcesRequest<SysdepsAllocator> req(getSysdepsAllocator());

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

			auto resp = recvReplyWithTail<managarm::fs::DrmIoctlGetResourcesReply>(
			    offer.descriptor().getHandle(), recv_resp
			);
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			for (size_t i = 0; i < resp.fb_ids_size(); i++) {
				if (i >= param->count_fbs)
					break;
				auto dest = reinterpret_cast<uint32_t *>(param->fb_id_ptr);
				dest[i] = resp.fb_ids(i);
			}
			param->count_fbs = resp.fb_ids_size();

			for (size_t i = 0; i < resp.crtc_ids_size(); i++) {
				if (i >= param->count_crtcs)
					break;
				auto dest = reinterpret_cast<uint32_t *>(param->crtc_id_ptr);
				dest[i] = resp.crtc_ids(i);
			}
			param->count_crtcs = resp.crtc_ids_size();

			for (size_t i = 0; i < resp.connector_ids_size(); i++) {
				if (i >= param->count_connectors)
					break;
				auto dest = reinterpret_cast<uint32_t *>(param->connector_id_ptr);
				dest[i] = resp.connector_ids(i);
			}
			param->count_connectors = resp.connector_ids_size();

			for (size_t i = 0; i < resp.encoder_ids_size(); i++) {
				if (i >= param->count_encoders)
					continue;
				auto dest = reinterpret_cast<uint32_t *>(param->encoder_id_ptr);
				dest[i] = resp.encoder_ids(i);
			}
			param->count_encoders = resp.encoder_ids_size();

			param->min_width = resp.min_width();
			param->max_width = resp.max_width();
			param->min_height = resp.min_height();
			param->max_height = resp.max_height();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_GETCONNECTOR: {
			auto param = reinterpret_cast<drm_mode_get_connector *>(arg);

			managarm::fs::DrmIoctlGetConnectorRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_connector_id(param->connector_id);
			req.set_max_modes(param->count_modes);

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
			auto conversation = offer.descriptor();
			if (dismissed(send_ioctl_req, send_req, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());

			auto resp = recvReplyWithTail<managarm::fs::DrmIoctlGetConnectorReply>(
			    conversation.getHandle(), recv_resp
			);
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			auto [recv_list] = exchangeMsgsSync(
			    conversation.getHandle(),
			    helix_ng::recvBuffer(
			        reinterpret_cast<void *>(param->modes_ptr),
			        param->count_modes * sizeof(drm_mode_modeinfo)
			    )
			);
			HEL_CHECK(recv_list.error());

			for (size_t i = 0; i < resp.encoders_size(); i++) {
				if (i >= param->count_encoders)
					continue;
				auto dest = reinterpret_cast<uint32_t *>(param->encoders_ptr);
				dest[i] = resp.encoders(i);
			}

			param->encoder_id = resp.encoder_id();
			param->connector_type = resp.connector_type();
			param->connector_type_id = resp.connector_type_id();
			param->connection = resp.connection();
			param->mm_width = resp.mm_width();
			param->mm_height = resp.mm_height();
			param->subpixel = resp.subpixel();
			param->pad = 0;
			param->count_encoders = resp.encoders_size();
			param->count_modes = resp.num_modes();

			if (param->props_ptr) {
				auto id_ptr = reinterpret_cast<uint32_t *>(param->props_ptr);
				auto val_ptr = reinterpret_cast<uint64_t *>(param->prop_values_ptr);

				for (size_t i = 0;
				     i < frg::min(
				         static_cast<size_t>(param->count_props), resp.obj_property_ids_size()
				     );
				     i++) {
					id_ptr[i] = resp.obj_property_ids(i);
					val_ptr[i] = resp.obj_property_values(i);
				}
			}

			param->count_props = resp.obj_property_ids_size();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_GETPROPERTY: {
			auto param = reinterpret_cast<drm_mode_get_property *>(arg);

			managarm::fs::DrmIoctlGetPropertyRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_property_id(param->prop_id);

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

			auto resp = recvReplyWithTail<managarm::fs::DrmIoctlGetPropertyReply>(
			    offer.descriptor().getHandle(), recv_resp
			);

			if (resp.error() != managarm::fs::Errors::SUCCESS) {
				mlibc::infoLogger() << "\e[31mmlibc: DRM_IOCTL_MODE_GETPROPERTY(" << param->prop_id
				                    << ") error " << (int)resp.error() << "\e[39m" << frg::endlog;
				*result = 0;
				return EINVAL;
			}

			memcpy(param->name, resp.property_name().data(), resp.property_name().size());
			param->count_values = resp.property_vals_size();
			param->flags = resp.property_flags();

			for (size_t i = 0;
			     i < param->count_values && i < resp.property_vals_size() && param->values_ptr;
			     i++) {
				auto dest = reinterpret_cast<uint64_t *>(param->values_ptr);
				dest[i] = resp.property_vals(i);
			}

			__ensure(resp.enum_name_size() == resp.enum_value_size());

			for (size_t i = 0; i < param->count_enum_blobs && i < resp.enum_name_size()
			                   && i < resp.enum_value_size();
			     i++) {
				auto dest = reinterpret_cast<drm_mode_property_enum *>(param->enum_blob_ptr);
				dest[i].value = resp.enum_value(i);
				strncpy(dest[i].name, resp.enum_name(i).data(), DRM_PROP_NAME_LEN);
			}

			param->count_enum_blobs = resp.enum_name_size();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_SETPROPERTY: {
			auto param = reinterpret_cast<drm_mode_connector_set_property *>(arg);

			managarm::fs::DrmIoctlSetPropertyRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_property_id(param->prop_id);
			req.set_property_value(param->value);
			req.set_obj_id(param->connector_id);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlSetPropertyReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			if (resp.error() != managarm::fs::Errors::SUCCESS) {
				mlibc::infoLogger() << "\e[31mmlibc: DRM_IOCTL_MODE_SETPROPERTY(" << param->prop_id
				                    << ") error " << (int)resp.error() << "\e[39m" << frg::endlog;
				*result = 0;
				return EINVAL;
			}

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_GETPROPBLOB: {
			auto param = reinterpret_cast<drm_mode_get_blob *>(arg);

			managarm::fs::DrmIoctlGetPropBlobRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_blob_id(param->blob_id);
			req.set_blob_size(param->length);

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
			auto conversation = offer.descriptor();
			if (dismissed(send_ioctl_req, send_req, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlGetPropBlobReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			uint8_t *dest = reinterpret_cast<uint8_t *>(param->data);
			auto [recv_data] = exchangeMsgsSync(
			    conversation.getHandle(),
			    helix_ng::recvBuffer(dest, std::min(param->length, resp.property_blob_size()))
			);
			HEL_CHECK(recv_data.error());

			if (resp.error() != managarm::fs::Errors::SUCCESS) {
				mlibc::infoLogger() << "\e[31mmlibc: DRM_IOCTL_MODE_GETPROPBLOB(" << param->blob_id
				                    << ") error " << (int)resp.error() << "\e[39m" << frg::endlog;
				*result = 0;
				return EINVAL;
			}

			param->length = resp.property_blob_size();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_GETPLANE: {
			auto param = reinterpret_cast<drm_mode_get_plane *>(arg);

			managarm::fs::DrmIoctlGetPlaneRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_plane_id(param->plane_id);
			req.set_format_types(param->count_format_types);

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
			auto conversation = offer.descriptor();
			if (dismissed(send_ioctl_req, send_req, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlGetPlaneReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->crtc_id = resp.crtc_id();
			param->fb_id = resp.fb_id();
			param->possible_crtcs = resp.possible_crtcs();
			param->gamma_size = resp.gamma_size();

			auto dest = reinterpret_cast<uint32_t *>(param->format_type_ptr);
			auto [recv_formats] = exchangeMsgsSync(
			    conversation.getHandle(),
			    helix_ng::recvBuffer(
			        dest,
			        std::min(resp.format_types(), param->count_format_types) * sizeof(uint32_t)
			    )
			);
			HEL_CHECK(recv_formats.error());

			param->count_format_types = resp.format_types();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_GETPLANERESOURCES: {
			auto param = reinterpret_cast<drm_mode_get_plane_res *>(arg);

			managarm::fs::DrmIoctlGetPlaneResourcesRequest<SysdepsAllocator> req(getSysdepsAllocator());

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

			auto resp = recvReplyWithTail<managarm::fs::DrmIoctlGetPlaneResourcesReply>(
			    offer.descriptor().getHandle(), recv_resp
			);
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			// FIXME: send this via a helix_ng buffer
			for (size_t i = 0; i < resp.plane_res_size(); i++) {
				if (i >= param->count_planes) {
					continue;
				}
				auto dest = reinterpret_cast<uint32_t *>(param->plane_id_ptr);
				dest[i] = resp.plane_res(i);
			}

			param->count_planes = resp.plane_res_size();

			*result = 0;

			return 0;
		}
		case DRM_IOCTL_MODE_GETENCODER: {
			auto param = reinterpret_cast<drm_mode_get_encoder *>(arg);

			managarm::fs::DrmIoctlGetEncoderRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_encoder_id(param->encoder_id);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlGetEncoderReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->encoder_type = resp.encoder_type();
			param->crtc_id = resp.crtc_id();
			param->possible_crtcs = resp.possible_crtcs();
			param->possible_clones = resp.possible_clones();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_CREATE_DUMB: {
			auto param = reinterpret_cast<drm_mode_create_dumb *>(arg);

			managarm::fs::DrmIoctlCreateDumbRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_width(param->width);
			req.set_height(param->height);
			req.set_bpp(param->bpp);
			req.set_flags(param->flags);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlCreateDumbReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->handle = resp.handle();
			param->pitch = resp.pitch();
			param->size = resp.size();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_ADDFB: {
			auto param = reinterpret_cast<drm_mode_fb_cmd *>(arg);

			managarm::fs::DrmIoctlAddFbRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_width(param->width);
			req.set_height(param->height);
			req.set_pitch(param->pitch);
			req.set_bpp(param->bpp);
			req.set_depth(param->depth);
			req.set_handle(param->handle);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlAddFbReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->fb_id = resp.fb_id();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_GETFB2: {
			auto param = reinterpret_cast<drm_mode_fb_cmd2 *>(arg);

			managarm::fs::DrmIoctlGetFb2Request<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_fb_id(param->fb_id);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlGetFb2Reply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			__ensure(resp.error() == managarm::fs::Errors::SUCCESS);

			memset(param->handles, 0, sizeof(param->handles));
			memset(param->pitches, 0, sizeof(param->pitches));
			memset(param->offsets, 0, sizeof(param->offsets));

			param->width = resp.width();
			param->height = resp.height();
			param->pixel_format = resp.pixel_format();
			param->modifier[0] = resp.modifier();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_ADDFB2: {
			auto param = reinterpret_cast<drm_mode_fb_cmd2 *>(arg);

			// TODO: Support offsets.
			if (param->flags & ~DRM_MODE_FB_MODIFIERS || param->offsets[0])
				return EINVAL;

			managarm::fs::DrmIoctlAddFbRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_width(param->width);
			req.set_height(param->height);
			req.set_pitch(param->pitches[0]);
			req.set_fourcc(param->pixel_format);
			req.set_handle(param->handles[0]);
			req.set_flags(param->flags);
			if (param->flags & DRM_MODE_FB_MODIFIERS)
				req.set_modifier(param->modifier[0]);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlAddFbReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->fb_id = resp.fb_id();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_RMFB: {
			auto param = reinterpret_cast<int *>(arg);

			managarm::fs::DrmIoctlRmFbRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_fb_id(*param);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlRmFbReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			__ensure(resp.error() == managarm::fs::Errors::SUCCESS);

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_MAP_DUMB: {
			auto param = reinterpret_cast<drm_mode_map_dumb *>(arg);

			managarm::fs::DrmIoctlMapDumbRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_handle(param->handle);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlMapDumbReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->offset = resp.offset();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_GETCRTC: {
			auto param = reinterpret_cast<drm_mode_crtc *>(arg);

			managarm::fs::DrmIoctlGetCrtcRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_crtc_id(param->crtc_id);

			auto [offer, send_ioctl_req, send_req, recv_resp, recv_data] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			        helix_ng::recvInline(),
			        helix_ng::recvBuffer(&param->mode, sizeof(drm_mode_modeinfo))
			    )
			);

			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, recv_resp, recv_data))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(recv_resp.error());
			managarm::fs::DrmIoctlGetCrtcReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			HEL_CHECK(recv_data.error());

			param->fb_id = resp.fb_id();
			param->x = resp.x();
			param->y = resp.y();
			param->gamma_size = resp.gamma_size();
			param->mode_valid = resp.mode_valid();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_SETCRTC: {
			auto param = reinterpret_cast<drm_mode_crtc *>(arg);

			managarm::fs::DrmIoctlSetCrtcRequest<SysdepsAllocator> req(getSysdepsAllocator());
			for (size_t i = 0; i < param->count_connectors; i++) {
				auto dest = reinterpret_cast<uint32_t *>(param->set_connectors_ptr);
				req.add_connector_ids(dest[i]);
			}
			req.set_x(param->x);
			req.set_y(param->y);
			req.set_crtc_id(param->crtc_id);
			req.set_fb_id(param->fb_id);
			req.set_mode_valid(param->mode_valid);

			auto [offer, send_ioctl_req, send_req, send_req_tail, send_mode, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
			        helix_ng::sendBuffer(&param->mode, sizeof(drm_mode_modeinfo)),
			        helix_ng::recvInline()
			    )
			);

			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_req_tail, send_mode, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_req_tail.error());
			HEL_CHECK(send_mode.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlSetCrtcReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_OBJ_GETPROPERTIES: {
			auto param = reinterpret_cast<drm_mode_obj_get_properties *>(arg);

			managarm::fs::DrmIoctlObjGetPropertiesRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_count_props(param->count_props);
			req.set_obj_id(param->obj_id);
			req.set_obj_type(param->obj_type);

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

			auto resp = recvReplyWithTail<managarm::fs::DrmIoctlObjGetPropertiesReply>(
			    offer.descriptor().getHandle(), recv_resp
			);
			__ensure(resp.error() == managarm::fs::Errors::SUCCESS);

			auto props = reinterpret_cast<uint32_t *>(param->props_ptr);
			auto prop_vals = reinterpret_cast<uint64_t *>(param->prop_values_ptr);

			for (size_t i = 0; i < resp.obj_property_ids_size(); i++) {
				if (i >= param->count_props) {
					break;
				}
				props[i] = resp.obj_property_ids(i);
				prop_vals[i] = resp.obj_property_values(i);
			}

			param->count_props = resp.obj_property_ids_size();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_PAGE_FLIP: {
			auto param = reinterpret_cast<drm_mode_crtc_page_flip *>(arg);

			managarm::fs::DrmIoctlPageFlipRequest<SysdepsAllocator> req(getSysdepsAllocator());
			__ensure(!(param->flags & ~DRM_MODE_PAGE_FLIP_EVENT));
			req.set_crtc_id(param->crtc_id);
			req.set_fb_id(param->fb_id);
			req.set_cookie(param->user_data);
			req.set_flags(param->flags);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlPageFlipReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_DIRTYFB: {
			auto param = reinterpret_cast<drm_mode_fb_dirty_cmd *>(arg);

			managarm::fs::DrmIoctlDirtyFbRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_fb_id(param->fb_id);
			req.set_flags(param->flags);
			req.set_color(param->color);
			auto clips = reinterpret_cast<drm_clip_rect *>(param->clips_ptr);
			for (size_t i = 0; i < param->num_clips; i++) {
				managarm::fs::Rect<SysdepsAllocator> clip(getSysdepsAllocator());
				clip.set_x1(clips[i].x1);
				clip.set_y1(clips[i].y1);
				clip.set_x2(clips[i].x2);
				clip.set_y2(clips[i].y2);
				req.add_clips(std::move(clip));
			}

			auto [offer, send_ioctl_req, send_req, send_req_tail, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_req_tail, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_req_tail.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlDirtyFbReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			if (resp.error() == managarm::fs::Errors::ILLEGAL_ARGUMENT) {
				return EINVAL;
			} else {
				__ensure(resp.error() == managarm::fs::Errors::SUCCESS);
				*result = 0;
				return 0;
			}
		}
		case DRM_IOCTL_MODE_CURSOR: {
			auto param = reinterpret_cast<drm_mode_cursor *>(arg);

			managarm::fs::DrmIoctlCursorRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(param->flags);
			req.set_crtc_id(param->crtc_id);

			if (param->flags == DRM_MODE_CURSOR_MOVE) {
				req.set_x(param->x);
				req.set_y(param->y);
			} else if (param->flags == DRM_MODE_CURSOR_BO) {
				req.set_width(param->width);
				req.set_height(param->height);
				req.set_handle(param->handle);
			} else {
				mlibc::infoLogger()
				    << "\e[35mmlibc: invalid flags in DRM_IOCTL_MODE_CURSOR\e[39m" << frg::endlog;
				return EINVAL;
			}

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlCursorReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			if (resp.error() == managarm::fs::Errors::NO_BACKING_DEVICE) {
				return ENXIO;
			} else if (resp.error() == managarm::fs::Errors::ILLEGAL_ARGUMENT) {
				return EINVAL;
			} else {
				*result = 0;
				return 0;
			}
		}
		case DRM_IOCTL_MODE_CURSOR2: {
			auto param = reinterpret_cast<drm_mode_cursor2 *>(arg);

			managarm::fs::DrmIoctlCursor2Request<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(param->flags);
			req.set_crtc_id(param->crtc_id);
			req.set_x(param->x);
			req.set_y(param->y);
			req.set_width(param->width);
			req.set_height(param->height);
			req.set_handle(param->handle);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlCursor2Reply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			if (resp.error() == managarm::fs::Errors::NO_BACKING_DEVICE) {
				return ENXIO;
			} else if (resp.error() == managarm::fs::Errors::ILLEGAL_ARGUMENT) {
				return EINVAL;
			} else {
				*result = 0;
				return 0;
			}
		}
		case DRM_IOCTL_MODE_DESTROY_DUMB: {
			auto param = reinterpret_cast<drm_mode_destroy_dumb *>(arg);

			managarm::fs::DrmIoctlDestroyDumbRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_handle(param->handle);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlDestroyDumbReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_CREATEPROPBLOB: {
			auto param = reinterpret_cast<drm_mode_create_blob *>(arg);

			managarm::fs::DrmIoctlCreatePropBlobRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_blob_size(param->length);

			auto [offer, send_ioctl_req, send_req, blob_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			        helix_ng::sendBuffer(reinterpret_cast<void *>(param->data), param->length),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, blob_req, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(blob_req.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlCreatePropBlobReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			__ensure(resp.error() == managarm::fs::Errors::SUCCESS);

			param->blob_id = resp.blob_id();

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_DESTROYPROPBLOB: {
			auto param = reinterpret_cast<drm_mode_destroy_blob *>(arg);

			managarm::fs::DrmIoctlDestroyPropBlobRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_blob_id(param->blob_id);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlDestroyPropBlobReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			__ensure(resp.error() == managarm::fs::Errors::SUCCESS);

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_ATOMIC: {
			auto param = reinterpret_cast<drm_mode_atomic *>(arg);

			managarm::fs::DrmIoctlAtomicRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(param->flags);
			req.set_cookie(param->user_data);

			size_t prop_count = 0;
			auto objs_ptr = reinterpret_cast<uint32_t *>(param->objs_ptr);
			auto count_props_ptr = reinterpret_cast<uint32_t *>(param->count_props_ptr);
			auto props_ptr = reinterpret_cast<uint32_t *>(param->props_ptr);
			auto prop_values_ptr = reinterpret_cast<uint64_t *>(param->prop_values_ptr);

			for (size_t i = 0; i < param->count_objs; i++) {
				/* list of modeobjs and their property count */
				req.add_obj_ids(objs_ptr[i]);
				req.add_prop_counts(count_props_ptr[i]);
				prop_count += count_props_ptr[i];
			}

			for (size_t i = 0; i < prop_count; i++) {
				/* array of property IDs */
				req.add_props(props_ptr[i]);
				/* array of property values */
				req.add_prop_values(prop_values_ptr[i]);
			}

			auto [offer, send_ioctl_req, send_req, send_req_tail, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_req_tail, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_req_tail.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlAtomicReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_MODE_LIST_LESSEES: {
			mlibc::infoLogger() << "\e[35mmlibc: DRM_IOCTL_MODE_LIST_LESSEES"
			                       " is not implemented correctly\e[39m"
			                    << frg::endlog;
			return EINVAL;
		}
		case DRM_IOCTL_MODE_SETGAMMA: {
			mlibc::infoLogger() << "\e[35mmlibc: DRM_IOCTL_MODE_SETGAMMA"
			                       " is not implemented correctly\e[39m"
			                    << frg::endlog;
			return 0;
		}
		case DRM_IOCTL_MODE_CREATE_LEASE: {
			auto param = reinterpret_cast<drm_mode_create_lease *>(arg);

			mlibc::infoLogger() << "\e[35mmlibc: DRM_IOCTL_MODE_CREATE_LEASE"
			                       " is a noop\e[39m"
			                    << frg::endlog;
			param->lessee_id = 1;
			param->fd = fd;
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_GEM_CLOSE: {
			auto param = reinterpret_cast<drm_gem_close *>(arg);

			managarm::fs::DrmIoctlGemCloseRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_handle(param->handle);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlGemCloseReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return EINVAL;

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_WAIT_VBLANK: {
			mlibc::infoLogger() << "\e[35mmlibc: DRM_IOCTL_WAIT_VBLANK"
			                       " is a noop\e[39m"
			                    << frg::endlog;
			return EOPNOTSUPP;
		}
		case DRM_IOCTL_PRIME_HANDLE_TO_FD: {
			auto param = reinterpret_cast<drm_prime_handle *>(arg);

			managarm::fs::DrmIoctlPrimeHandleToFdRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_prime_handle(param->handle);
			req.set_flags(param->flags);

			auto [offer, send_ioctl_req, send_req, send_creds, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			        helix_ng::imbueCredentials(),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_creds, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_creds.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlPrimeHandleToFdReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->fd = resp.prime_fd();
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_PRIME_FD_TO_HANDLE: {
			auto param = reinterpret_cast<drm_prime_handle *>(arg);

			managarm::fs::DrmIoctlPrimeFdToHandleRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(param->flags);

			auto [offer, send_ioctl_req, send_req, send_creds, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			        helix_ng::imbueCredentials(getHandleForFd(param->fd)),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_creds, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_creds.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlPrimeFdToHandleReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() == managarm::fs::Errors::FILE_NOT_FOUND) {
				return EBADF;
			} else {
				__ensure(resp.error() == managarm::fs::Errors::SUCCESS);
			}

			param->handle = resp.prime_handle();
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_CREATE: {
			auto param = reinterpret_cast<drm_syncobj_create *>(arg);

			managarm::fs::DrmIoctlSyncobjCreateRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(param->flags);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlSyncobjCreateReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->handle = resp.handle();
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_DESTROY: {
			auto param = reinterpret_cast<drm_syncobj_destroy *>(arg);

			managarm::fs::DrmIoctlSyncobjDestroyRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_handle(param->handle);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlSyncobjDestroyReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD: {
			auto param = reinterpret_cast<drm_syncobj_handle *>(arg);

			managarm::fs::DrmIoctlSyncobjHandleToFdRequest<SysdepsAllocator> req(
			    getSysdepsAllocator()
			);
			req.set_handle(param->handle);
			req.set_flags(param->flags);

			// Our credentials let the server install the new fd.
			auto [offer, send_ioctl_req, send_req, send_creds, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			        helix_ng::imbueCredentials(),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_creds, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_creds.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlSyncobjHandleToFdReply<SysdepsAllocator> resp(getSysdepsAllocator()
			);
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->fd = resp.fd();
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_FD_TO_HANDLE: {
			auto param = reinterpret_cast<drm_syncobj_handle *>(arg);

			// The server identifies the syncobj (or sync_file) by the credentials of its fd.
			auto fd_handle = getHandleForFd(param->fd);
			if (!fd_handle)
				return EBADF;

			managarm::fs::DrmIoctlSyncobjFdToHandleRequest<SysdepsAllocator> req(
			    getSysdepsAllocator()
			);
			req.set_handle(param->handle);
			req.set_flags(param->flags);

			auto [offer, send_ioctl_req, send_req, send_creds, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadOnly(req, getSysdepsAllocator()),
			        helix_ng::imbueCredentials(fd_handle),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_creds, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_creds.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlSyncobjFdToHandleReply<SysdepsAllocator> resp(getSysdepsAllocator()
			);
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			param->handle = resp.handle();
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_WAIT:
		case DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT: {
			bool timeline = request == DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT;

			// Both structs only differ in the points of drm_syncobj_timeline_wait.
			uint64_t handles_ptr, points_ptr = 0;
			int64_t timeout_nsec;
			uint32_t count_handles, flags;
			uint32_t *first_signaled;
			if (timeline) {
				auto param = reinterpret_cast<drm_syncobj_timeline_wait *>(arg);
				handles_ptr = param->handles;
				points_ptr = param->points;
				timeout_nsec = param->timeout_nsec;
				count_handles = param->count_handles;
				flags = param->flags;
				first_signaled = &param->first_signaled;
			} else {
				auto param = reinterpret_cast<drm_syncobj_wait *>(arg);
				handles_ptr = param->handles;
				timeout_nsec = param->timeout_nsec;
				count_handles = param->count_handles;
				flags = param->flags;
				first_signaled = &param->first_signaled;
			}

			managarm::fs::DrmIoctlSyncobjWaitRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(flags);
			req.set_timeout_nsec(timeout_nsec);
			for (uint32_t i = 0; i < count_handles; i++) {
				req.add_handles(reinterpret_cast<uint32_t *>(handles_ptr)[i]);
				// Like on Linux, NULL points wait for point 0 of every handle.
				if (timeline)
					req.add_points(points_ptr ? reinterpret_cast<uint64_t *>(points_ptr)[i] : 0);
			}

			auto [offer, send_ioctl_req, send_req, send_req_tail, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_req_tail, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_req_tail.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlSyncobjWaitReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			if (resp.timed_out())
				return ETIME;

			*first_signaled = resp.first_signaled();
			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_RESET: {
			auto param = reinterpret_cast<drm_syncobj_array *>(arg);

			managarm::fs::DrmIoctlSyncobjResetRequest<SysdepsAllocator> req(getSysdepsAllocator());
			for (uint32_t i = 0; i < param->count_handles; i++)
				req.add_handles(reinterpret_cast<uint32_t *>(param->handles)[i]);

			auto [offer, send_ioctl_req, send_req, send_req_tail, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_req_tail, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_req_tail.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlSyncobjResetReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_SIGNAL:
		case DRM_IOCTL_SYNCOBJ_TIMELINE_SIGNAL: {
			managarm::fs::DrmIoctlSyncobjSignalRequest<SysdepsAllocator> req(getSysdepsAllocator());
			if (request == DRM_IOCTL_SYNCOBJ_TIMELINE_SIGNAL) {
				auto param = reinterpret_cast<drm_syncobj_timeline_array *>(arg);
				if (param->flags)
					return EINVAL;
				auto points = reinterpret_cast<uint64_t *>(param->points);
				for (uint32_t i = 0; i < param->count_handles; i++) {
					req.add_handles(reinterpret_cast<uint32_t *>(param->handles)[i]);
					// Like on Linux, NULL points signal point 0 of every handle.
					req.add_points(points ? points[i] : 0);
				}
			} else {
				auto param = reinterpret_cast<drm_syncobj_array *>(arg);
				for (uint32_t i = 0; i < param->count_handles; i++)
					req.add_handles(reinterpret_cast<uint32_t *>(param->handles)[i]);
			}

			auto [offer, send_ioctl_req, send_req, send_req_tail, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
			        helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			        helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
			        helix_ng::recvInline()
			    )
			);
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_req_tail, recv_resp))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_req_tail.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlSyncobjSignalReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_QUERY: {
			auto param = reinterpret_cast<drm_syncobj_timeline_array *>(arg);

			managarm::fs::DrmIoctlSyncobjQueryRequest<SysdepsAllocator> req(getSysdepsAllocator());
			req.set_flags(param->flags);
			for (uint32_t i = 0; i < param->count_handles; i++)
				req.add_handles(reinterpret_cast<uint32_t *>(param->handles)[i]);

			auto [offer, send_ioctl_req, send_req, send_req_tail, recv_resp, recv_points] =
			    exchangeMsgsSync(
			        handle,
			        helix_ng::offer(
			            helix_ng::sendBragiHeadOnly(ioctl_req, getSysdepsAllocator()),
			            helix_ng::sendBragiHeadTail(req, getSysdepsAllocator()),
			            helix_ng::recvInline(),
			            helix_ng::recvBuffer(
			                reinterpret_cast<void *>(param->points),
			                param->count_handles * sizeof(uint64_t)
			            )
			        )
			    );
			HEL_CHECK(offer.error());
			if (dismissed(send_ioctl_req, send_req, send_req_tail, recv_resp, recv_points))
				return ENOTTY;
			HEL_CHECK(send_ioctl_req.error());
			HEL_CHECK(send_req.error());
			HEL_CHECK(send_req_tail.error());
			HEL_CHECK(recv_resp.error());

			managarm::fs::DrmIoctlSyncobjQueryReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;
			HEL_CHECK(recv_points.error());

			*result = 0;
			return 0;
		}
		case DRM_IOCTL_SYNCOBJ_TRANSFER: {
			auto param = reinterpret_cast<drm_syncobj_transfer *>(arg);

			managarm::fs::DrmIoctlSyncobjTransferRequest<SysdepsAllocator> req(
			    getSysdepsAllocator()
			);
			req.set_src_handle(param->src_handle);
			req.set_dst_handle(param->dst_handle);
			req.set_src_point(param->src_point);
			req.set_dst_point(param->dst_point);
			req.set_flags(param->flags);

			auto [offer, send_ioctl_req, send_req, recv_resp] = exchangeMsgsSync(
			    handle,
			    helix_ng::offer(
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

			managarm::fs::DrmIoctlSyncobjTransferReply<SysdepsAllocator> resp(getSysdepsAllocator());
			resp.ParseFromArray(recv_resp.data(), recv_resp.length());
			if (resp.error() != managarm::fs::Errors::SUCCESS)
				return resp.error() | toErrno;

			*result = 0;
			return 0;
		}
	}

	mlibc::infoLogger() << "mlibc: Unexpected DRM ioctl with number: 0x"
	                    << frg::hex_fmt(_IOC_NR(request))
	                    << " (raw request: " << frg::hex_fmt(request) << ")" << frg::endlog;
	return EINVAL;
}

} // namespace mlibc
