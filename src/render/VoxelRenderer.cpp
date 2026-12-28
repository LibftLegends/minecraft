#include "../../src/render/VoxelRenderer.hpp"
#include "../../src/diagnostics/RuntimeAnalytics.hpp"
#include "../../src/physics/PlayerGeometry.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cmath>
#include <vector>
#include <chrono>

const int VoxelRenderer::OVERLAY_W = 512;
const int VoxelRenderer::OVERLAY_H = 640;

VoxelRenderer::VoxelRenderer()
{
	_debug_overlay_fb.width = OVERLAY_W;
	_debug_overlay_fb.height = OVERLAY_H;
	_debug_overlay_fb.pixels = _debug_overlay_buf;
	_overlay_frame = 0U;
	_gpu_debug_overlay_valid = false;
	_software_diagnostic_frame = 0U;
	_software_visibility_cache_valid = false;
	_software_visibility_geometry_signature = 0U;
	_software_visibility_camera_x = 0.0;
	_software_visibility_camera_y = 0.0;
	_software_visibility_camera_z = 0.0;
	_software_visibility_camera_yaw = 0.0;
	_software_visibility_camera_pitch = 0.0;
	_software_visibility_width = 0;
	_software_visibility_height = 0;
	_software_visibility_render_distance = 0;
	_software_visibility_loaded_chunk_count = -1;
	_software_visibility_center_chunk_x = 0;
	_software_visibility_center_chunk_z = 0;
}

VoxelRenderer::VoxelRenderer(const VoxelRenderer &other)
{
	(void)other;
	_debug_overlay_fb.width = OVERLAY_W;
	_debug_overlay_fb.height = OVERLAY_H;
	_debug_overlay_fb.pixels = _debug_overlay_buf;
	_overlay_frame = 0U;
	_gpu_debug_overlay_valid = false;
	_software_diagnostic_frame = 0U;
	_software_visibility_cache_valid = false;
	_software_visibility_geometry_signature = 0U;
	_software_visibility_camera_x = 0.0;
	_software_visibility_camera_y = 0.0;
	_software_visibility_camera_z = 0.0;
	_software_visibility_camera_yaw = 0.0;
	_software_visibility_camera_pitch = 0.0;
	_software_visibility_width = 0;
	_software_visibility_height = 0;
	_software_visibility_render_distance = 0;
	_software_visibility_loaded_chunk_count = -1;
	_software_visibility_center_chunk_x = 0;
	_software_visibility_center_chunk_z = 0;
}

VoxelRenderer::~VoxelRenderer()
{
}

VoxelRenderer &VoxelRenderer::operator=(const VoxelRenderer &other)
{
	(void)other;
	return (*this);
}

void VoxelRenderer::render_gpu_overlay(const RenderDebug *debug,
	const Camera &camera, const World &world)
{
	const int32_t overlay_scope = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::GPU_OVERLAY);
	_overlay_frame += 1U;
	bool debug_overlay_changed = false;
	if (debug == nullptr)
		_gpu_debug_overlay_valid = false;
	else if (!_gpu_debug_overlay_valid || (_overlay_frame % 15U == 1U
		&& _overlay_frame >= _gpu_debug_overlay_retry_frame))
	{
		std::fill_n(_debug_overlay_buf, OVERLAY_W * OVERLAY_H, 0U);
		DebugOverlayRenderer::draw_debug_overlay(_debug_overlay_fb, debug);
		_gpu_debug_overlay_valid = true;
		debug_overlay_changed = true;
	}
	GpuOverlayRenderer::ItemMarker markers[GpuOverlayRenderer::MAX_ITEM_MARKERS];
	const int32_t marker_scope = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::GPU_ITEM_MARKERS);
	const std::size_t marker_count = this->collect_world_item_markers(OVERLAY_W,
		OVERLAY_H, camera, world, markers);
	if (marker_scope == FT_ERR_SUCCESS)
		(void)RuntimeAnalytics::end_scope();
	if (debug_overlay_changed)
	{
		const int32_t transfer_scope = RuntimeAnalytics::begin_scope(
			RuntimeAnalyticsScope::GPU_OVERLAY_TRANSFER);
		const auto upload_start = std::chrono::steady_clock::now();
		this->gpu.upload_overlay(_debug_overlay_buf, OVERLAY_W, OVERLAY_H);
		if (std::chrono::steady_clock::now() - upload_start >= std::chrono::milliseconds(4))
			_gpu_debug_overlay_retry_frame = _overlay_frame + 60U;
		if (transfer_scope == FT_ERR_SUCCESS)
			(void)RuntimeAnalytics::end_scope();
	}
	if (_gpu_debug_overlay_valid || marker_count != 0U)
	{
		const int32_t draw_scope = RuntimeAnalytics::begin_scope(
			RuntimeAnalyticsScope::GPU_OVERLAY_DRAW);
		if (_gpu_debug_overlay_valid)
			this->gpu.draw_overlay();
		this->gpu.draw_item_markers(markers, marker_count, OVERLAY_W, OVERLAY_H);
		if (draw_scope == FT_ERR_SUCCESS)
			(void)RuntimeAnalytics::end_scope();
	}
	if (overlay_scope == FT_ERR_SUCCESS)
		(void)RuntimeAnalytics::end_scope();
}

void VoxelRenderer::refresh_world_items(const Camera &camera, const World &world)
{
	const WorldItemStore *items = world.item_store();
	if (items == nullptr)
	{
		this->_marker_store = nullptr;
		this->_marker_query.count = 0U;
		return ;
	}
	const uint64_t epoch = world.chunk_streamer.world_epoch();
	if (this->_marker_world != &world || this->_marker_world_epoch != epoch
		|| this->_marker_store != items)
	{
		this->_marker_world = &world;
		this->_marker_world_epoch = epoch;
		this->_marker_store = items;
		this->_marker_query.count = 0U;
		this->_marker_query.revision = 0U;
		this->_item_visibility = {};
		this->_marker_query_frame = 0U;
		this->_marker_ray_cursor = 0U;
	}
	const uint64_t frame = ++this->_marker_frame;
	auto &positions = this->_marker_query;
	if (this->_marker_query_frame == 0U || frame - this->_marker_query_frame >= 2U)
	{
		const RuntimeAnalyticsTimer query_timer(RuntimeAnalyticsScope::ITEM_MARKER_QUERY);
		const int32_t result = items->refresh_render_positions(camera.x, camera.y,
			camera.z, positions);
		if (result == FT_ERR_SUCCESS)
			this->_marker_query_frame = frame;
		else if (result != FT_ERR_THREAD_BUSY || frame - this->_marker_query_frame > 4U)
		{
			positions.count = 0U;
			positions.revision = 0U;
		}
	}
}

std::size_t VoxelRenderer::collect_world_item_markers(int32_t width,
	int32_t height, const Camera &camera, const World &world,
	GpuOverlayRenderer::ItemMarker *markers)
{
	if (width <= 0 || height <= 0)
		return (0U);
	const uint64_t frame = this->_marker_frame;
	auto &positions = this->_marker_query;
	if (positions.count == 0U)
	{
		this->_item_visibility = {};
		return (0U);
	}
	const std::size_t marker_count = std::min<std::size_t>(
		positions.count, GpuOverlayRenderer::MAX_ITEM_MARKERS);
	std::partial_sort(positions.positions.begin(),
		positions.positions.begin() + static_cast<std::ptrdiff_t>(marker_count),
		positions.positions.begin() + static_cast<std::ptrdiff_t>(positions.count), [&camera](const auto &left, const auto &right)
		{
			const double left_x = left.x - camera.x;
			const double left_y = left.y - camera.y;
			const double left_z = left.z - camera.z;
			const double right_x = right.x - camera.x;
			const double right_y = right.y - camera.y;
			const double right_z = right.z - camera.z;
			const double left_distance = left_x * left_x + left_y * left_y
				+ left_z * left_z;
			const double right_distance = right_x * right_x
				+ right_y * right_y + right_z * right_z;
			if (left_distance < right_distance)
				return (true);
			if (right_distance < left_distance)
				return (false);
			return (left.entity_id < right.entity_id);
		});
	static const double tangent_half_fov = 0.83909963117728;
	double forward_x = 0.0;
	double forward_y = 0.0;
	double forward_z = 0.0;
	PlayerGeometry::camera_forward(camera, &forward_x, &forward_y, &forward_z);
	const double right_x = std::cos(camera.yaw);
	const double right_z = -std::sin(camera.yaw);
	const double up_x = -forward_y * std::sin(camera.yaw);
	const double up_y = std::cos(camera.pitch);
	const double up_z = -forward_y * std::cos(camera.yaw);
	const double focal_length = static_cast<double>(width)
		/ (2.0 * tangent_half_fov);
	struct ProjectedItem
	{
		GpuOverlayRenderer::ItemMarker marker;
		double offset_x;
		double offset_y;
		double offset_z;
		double distance;
	};
	std::array<ProjectedItem, GpuOverlayRenderer::MAX_ITEM_MARKERS> projected;
	decltype(this->_item_visibility) visibility = {};
	std::size_t projected_count = 0U;
	for (std::size_t index = 0U; index < marker_count; ++index)
	{
		const WorldItemRenderPosition &item = positions.positions[index];
		// The GPU draws block drops in the depth-tested world pass.
		if (this->gpu.is_ready() && EntityModel::is_block_drop(item.item_id))
			continue ;
		const double radius_y = item.y - camera.y;
		const double radius_x = item.x - camera.x;
		const double radius_z = item.z - camera.z;
		if (radius_x * radius_x + radius_y * radius_y + radius_z * radius_z > 32.0 * 32.0)
			break ;
		const double offset_x = radius_x;
		const double offset_y = radius_y + 0.12;
		const double offset_z = radius_z;
		const double depth = offset_x * forward_x + offset_y * forward_y
			+ offset_z * forward_z;
		if (depth < 0.25 || depth > 32.0)
			continue ;
		const double right_projection = offset_x * right_x
			+ offset_z * right_z;
		const double up_projection = offset_x * up_x
			+ offset_y * up_y + offset_z * up_z;
		const int32_t screen_x = static_cast<int32_t>(
			static_cast<double>(width) * 0.5
			+ right_projection * focal_length / depth);
		const int32_t screen_y = static_cast<int32_t>(
			static_cast<double>(height) * 0.5
			- up_projection * focal_length / depth);
		const bool block_drop = EntityModel::is_block_drop(item.item_id);
		const int32_t radius = block_drop
			? static_cast<int32_t>(std::clamp(0.19 * focal_length / depth, 3.0, 48.0))
			: std::max(2, std::min(5, static_cast<int32_t>(7.0 / std::sqrt(depth))));
		if (screen_x + radius < 0 || screen_y + radius < 0
			|| screen_x - radius >= width || screen_y - radius >= height)
			continue ;
		const double distance = std::sqrt(offset_x * offset_x
			+ offset_y * offset_y + offset_z * offset_z);
		const uint32_t hash = static_cast<uint32_t>(item.item_id) * 2654435761U;
		const uint32_t color = block_drop ? RendererColor::block_color(
			static_cast<uint32_t>(item.item_id - MinecraftItemCatalog::BLOCK_ITEM_ID_BASE),
			CHUNK_MESH_FACE_UP) : RendererColor::rgba(
			static_cast<uint8_t>(75U + (hash & 0x9FU)),
			static_cast<uint8_t>(75U + ((hash >> 8U) & 0x9FU)),
			static_cast<uint8_t>(75U + ((hash >> 16U) & 0x9FU)));
		projected[projected_count] = {{screen_x, screen_y, radius, color},
			offset_x, offset_y, offset_z, distance};
		const auto previous = std::find_if(this->_item_visibility.begin(),
			this->_item_visibility.end(), [&item](const ItemVisibility &entry)
			{ return (entry.entity_id == item.entity_id); });
		if (previous != this->_item_visibility.end())
			visibility[projected_count] = *previous;
		visibility[projected_count].entity_id = item.entity_id;
		++projected_count;
	}
	if (projected_count != 0U)
	{
		const RuntimeAnalyticsTimer ray_timer(RuntimeAnalyticsScope::ITEM_MARKER_RAYCAST);
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(750);
		constexpr std::size_t max_rays = 8U;
		std::size_t rays = 0U;
		this->_marker_ray_cursor %= projected_count;
		for (std::size_t visited = 0U; visited < projected_count; ++visited)
		{
			const std::size_t index = this->_marker_ray_cursor;
			auto &entry = visibility[index];
			const auto &item = projected[index];
			this->_marker_ray_cursor = (index + 1U) % projected_count;
			if (item.distance <= 0.45)
			{
				entry.checked_frame = frame;
				entry.visible = true;
				continue ;
			}
			int32_t block_x = 0;
			int32_t block_y = 0;
			int32_t block_z = 0;
			const int32_t result = world.raycast_solid(camera.x, camera.y,
				camera.z, item.offset_x / item.distance, item.offset_y / item.distance,
				item.offset_z / item.distance, item.distance - 0.3, &block_x,
				&block_y, &block_z, false);
			if (result == FT_ERR_THREAD_BUSY)
				break ;
			entry.checked_frame = frame;
			entry.visible = result == FT_ERR_NOT_FOUND || result == FT_ERR_INVALID_ARGUMENT;
			if (++rays >= max_rays || std::chrono::steady_clock::now() >= deadline)
				break ;
		}
	}
	this->_item_visibility = visibility;
	std::size_t rendered = 0U;
	for (std::size_t index = 0U; index < projected_count; ++index)
	{
		const auto &entry = visibility[index];
		if (entry.visible && frame - entry.checked_frame <= 12U)
			markers[rendered++] = projected[index].marker;
	}
	return (rendered);
}

void VoxelRenderer::draw_world_item_markers(ft_render_framebuffer &framebuffer,
	const Camera &camera, const World &world)
{
	if (framebuffer.pixels == nullptr)
		return ;
	GpuOverlayRenderer::ItemMarker markers[GpuOverlayRenderer::MAX_ITEM_MARKERS];
	const std::size_t count = this->collect_world_item_markers(framebuffer.width,
		framebuffer.height, camera, world, markers);
	for (std::size_t index = 0U; index < count; ++index)
	{
		const auto &marker = markers[index];
		const int32_t left = std::max(0, marker.x - marker.radius);
		const int32_t top = std::max(0, marker.y - marker.radius);
		const int32_t right = std::min(framebuffer.width, marker.x + marker.radius + 1);
		const int32_t bottom = std::min(framebuffer.height, marker.y + marker.radius + 1);
		for (int32_t y = top; y < bottom; ++y)
		{
			for (int32_t x = left; x < right; ++x)
			{
				const bool border = x == marker.x - marker.radius
					|| x == marker.x + marker.radius || y == marker.y - marker.radius
					|| y == marker.y + marker.radius;
				framebuffer.pixels[static_cast<std::size_t>(y)
					* static_cast<std::size_t>(framebuffer.width)
					+ static_cast<std::size_t>(x)] = border
					? RendererColor::rgba(20U, 20U, 20U) : marker.color;
			}
		}
	}
}

void VoxelRenderer::render_world_gpu(const Camera &camera, const World &world,
	const RenderDebug *debug)
{
	int32_t analytics_error;

	analytics_error = RuntimeAnalytics::begin_scope(RuntimeAnalyticsScope::VOXEL_RENDER_GPU);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU render scope start failed (%d)\n",
			analytics_error);
	this->refresh_world_items(camera, world);
	this->gpu.render(camera, world, &this->_marker_query);
	/* Most of the underwater look is the short fog drawn by the world pass; a
	 * light blue wash on top completes it. */
	if (GpuWorldRenderer::is_underwater(camera, world))
		this->gpu.draw_tint(0.05f, 0.35f, 0.75f, 0.18f);
	render_gpu_overlay(debug, camera, world);
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU render scope end failed (%d)\n",
			analytics_error);
}

void VoxelRenderer::render_world_software(ft_render_framebuffer &framebuffer,
	const Camera &camera, const World &world, const RenderDebug *debug)
{
	ft_render_framebuffer	render_target;
	RenderCache				render_cache;
	RenderDebug				local_debug;
	int32_t analytics_error;
#if defined(LIBFT_ENABLE_ANALYTICS)
	std::size_t software_candidates;
	std::size_t software_visible_chunks;
	std::size_t software_visible_triangles;
	uint64_t software_slowest_chunk_us;
	int32_t software_slowest_chunk_x;
	int32_t software_slowest_chunk_z;
	std::size_t software_timed_chunks;
	std::chrono::steady_clock::time_point chunk_start;
	uint64_t chunk_us;
	ft_bool collect_software_detail;
	ft_bool timed_chunk;
#endif

	analytics_error = RuntimeAnalytics::begin_scope(RuntimeAnalyticsScope::VOXEL_RENDER_SOFTWARE);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: software render scope start failed (%d)\n",
			analytics_error);

	if (framebuffer.pixels == nullptr || framebuffer.width <= 0
		|| framebuffer.height <= 0)
	{
		analytics_error = RuntimeAnalytics::end_scope();
		if (analytics_error != FT_ERR_SUCCESS)
			std::fprintf(stderr, "Analytics: software render scope end failed (%d)\n",
				analytics_error);
		return ;
	}
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::SOFTWARE_PREPARE);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: software prepare scope start failed (%d)\n",
			analytics_error);
	render_target = this->target.prepare(framebuffer);
	render_cache.configure(camera, render_target.width, render_target.height,
		world.active_render_distance);
	local_debug.fps = 0.0;
	local_debug.frame_ms = 0.0;
	local_debug.visible_chunks = 0;
	local_debug.loaded_chunks = world.loaded_chunk_count;
	local_debug.render_distance = world.active_render_distance;
	local_debug.selected_block_id = 0U;
	if (debug != nullptr)
		local_debug = *debug;
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: software prepare scope end failed (%d)\n",
			analytics_error);
	SkyboxRenderer::clear_frame(render_target, this->target.depth_buffer(),
		camera);
	const bool visibility_cache_matches =
		_software_visibility_cache_valid
		&& _software_visibility_geometry_signature == world.geometry_revision
		&& std::abs(_software_visibility_camera_x - camera.x) <= 1.0e-9
		&& std::abs(_software_visibility_camera_y - camera.y) <= 1.0e-9
		&& std::abs(_software_visibility_camera_z - camera.z) <= 1.0e-9
		&& std::abs(_software_visibility_camera_yaw - camera.yaw) <= 1.0e-9
		&& std::abs(_software_visibility_camera_pitch - camera.pitch) <= 1.0e-9
		&& _software_visibility_width == render_target.width
		&& _software_visibility_height == render_target.height
		&& _software_visibility_render_distance == world.active_render_distance
		&& _software_visibility_loaded_chunk_count == world.loaded_chunk_count
		&& _software_visibility_center_chunk_x == world.center_chunk_x
		&& _software_visibility_center_chunk_z == world.center_chunk_z;
	if (!visibility_cache_matches)
	{
		_software_visible_chunk_slots.clear();
		for (int32_t index = 0; index < world.chunk_count; ++index)
		{
			const WorldChunk &chunk = world.chunks[index];
			if (chunk.initialized
				&& MeshCuller::chunk_is_visible(camera, chunk, render_cache))
			{
				_software_visible_chunk_slots.push_back(index);
			}
		}
		_software_visibility_geometry_signature = world.geometry_revision;
		_software_visibility_camera_x = camera.x;
		_software_visibility_camera_y = camera.y;
		_software_visibility_camera_z = camera.z;
		_software_visibility_camera_yaw = camera.yaw;
		_software_visibility_camera_pitch = camera.pitch;
		_software_visibility_width = render_target.width;
		_software_visibility_height = render_target.height;
		_software_visibility_render_distance = world.active_render_distance;
		_software_visibility_loaded_chunk_count = world.loaded_chunk_count;
		_software_visibility_center_chunk_x = world.center_chunk_x;
		_software_visibility_center_chunk_z = world.center_chunk_z;
		_software_visibility_cache_valid = true;
	}
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::SOFTWARE_MESHES);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: software mesh scope start failed (%d)\n",
			analytics_error);
	#if defined(LIBFT_ENABLE_ANALYTICS)
	this->_software_diagnostic_frame += 1U;
	collect_software_detail = RuntimeAnalytics::is_enabled()
		&& this->_software_diagnostic_frame % 120U == 0U
		? FT_TRUE : FT_FALSE;
	software_candidates = 0U;
	software_visible_chunks = 0U;
	software_visible_triangles = 0U;
	software_slowest_chunk_us = 0U;
	software_slowest_chunk_x = 0;
	software_slowest_chunk_z = 0;
	software_timed_chunks = 0U;
	#endif
	for (int32_t visible_index = 0; visible_index
		< static_cast<int32_t>(_software_visible_chunk_slots.size());
		visible_index++)
	{
		const int32_t i = _software_visible_chunk_slots[
			static_cast<std::size_t>(visible_index)];
		#if defined(LIBFT_ENABLE_ANALYTICS)
		timed_chunk = FT_FALSE;
		if (collect_software_detail != FT_FALSE
			&& software_timed_chunks < 16U)
		{
			software_candidates += 1U;
			software_timed_chunks += 1U;
			timed_chunk = FT_TRUE;
			chunk_start = std::chrono::steady_clock::now();
		}
		#endif
		if (this->mesh_renderer.draw_mesh_visible(render_target,
				this->target.depth_buffer(), camera, render_cache,
				world.chunks[i]))
		{
			local_debug.visible_chunks = local_debug.visible_chunks + 1;
			#if defined(LIBFT_ENABLE_ANALYTICS)
			if (collect_software_detail != FT_FALSE)
			{
				software_visible_chunks += 1U;
				software_visible_triangles +=
					world.chunks[i].mesh.indices.size() / 3U;
			}
			#endif
		}
		#if defined(LIBFT_ENABLE_ANALYTICS)
		if (timed_chunk != FT_FALSE)
		{
			chunk_us = static_cast<uint64_t>(std::chrono::duration_cast<
				std::chrono::microseconds>(std::chrono::steady_clock::now()
					- chunk_start).count());
			if (chunk_us > software_slowest_chunk_us)
			{
				software_slowest_chunk_us = chunk_us;
				software_slowest_chunk_x = world.chunks[i].chunk_x;
				software_slowest_chunk_z = world.chunks[i].chunk_z;
			}
		}
		#endif
	}
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: software mesh scope end failed (%d)\n",
			analytics_error);
#if defined(LIBFT_ENABLE_ANALYTICS)
	if (collect_software_detail != FT_FALSE
		&& software_slowest_chunk_us >= 8000U)
		std::fprintf(stderr,
			"[Analytics][Render] software_mesh_breakdown candidates=%zu "
			"visible_chunks=%zu visible_triangles=%zu slowest_chunk=(%d,%d) "
			"slowest_us=%llu\n", software_candidates, software_visible_chunks,
			software_visible_triangles, software_slowest_chunk_x,
			software_slowest_chunk_z,
			static_cast<unsigned long long>(software_slowest_chunk_us));
#endif
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::SOFTWARE_POSTPROCESS);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: software postprocess scope start failed (%d)\n",
			analytics_error);
	this->target.blit_to(framebuffer);
	if (debug != nullptr)
	DebugOverlayRenderer::draw_debug_overlay(framebuffer, &local_debug);
	this->refresh_world_items(camera, world);
	this->draw_world_item_markers(framebuffer, camera, world);
	DebugOverlayRenderer::draw_crosshair(framebuffer);
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: software postprocess scope end failed (%d)\n",
			analytics_error);
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: software render scope end failed (%d)\n",
			analytics_error);
}

void VoxelRenderer::render_world(ft_render_framebuffer &framebuffer,
	const Camera &camera, const World &world, double display_fps)
{
	RenderDebug	debug;

	if (display_fps < 0.0)
	{
		this->render_world(framebuffer, camera, world,
			static_cast<const RenderDebug *>(nullptr));
		return ;
	}
	debug.fps = display_fps;
	debug.frame_ms = 0.0;
	debug.visible_chunks = 0;
	debug.loaded_chunks = world.loaded_chunk_count;
	debug.render_distance = world.active_render_distance;
	debug.selected_block_id = 0U;
	this->render_world(framebuffer, camera, world, &debug);
}

void VoxelRenderer::render_world(ft_render_framebuffer &framebuffer,
	const Camera &camera, const World &world, const RenderDebug *debug)
{
	int32_t analytics_error;

	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::VOXEL_RENDER_WORLD);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: world render scope start failed (%d)\n",
			analytics_error);
	if (this->gpu.is_ready())
	{
		render_world_gpu(camera, world, debug);
		analytics_error = RuntimeAnalytics::end_scope();
		if (analytics_error != FT_ERR_SUCCESS)
			std::fprintf(stderr, "Analytics: world render scope end failed (%d)\n",
				analytics_error);
		return ;
	}
	render_world_software(framebuffer, camera, world, debug);
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: world render scope end failed (%d)\n",
			analytics_error);
}

void VoxelRenderer::preload_assets()
{
	(void)TextureAtlas::instance();
}

int32_t VoxelRenderer::initialize_gpu(int width, int height)
{
	if (!this->gpu.initialize(width, height))
		return (FT_ERR_INVALID_STATE);
	_gpu_debug_overlay_valid = false;
	_gpu_debug_overlay_retry_frame = 0U;
	return (FT_ERR_SUCCESS);
}

void VoxelRenderer::resize_gpu(int width, int height)
{
	if (this->gpu.is_ready())
		this->gpu.resize(width, height);
}

GpuRenderer *VoxelRenderer::get_gpu_renderer()
{
	return (gpu.is_ready() ? &gpu : nullptr);
}
