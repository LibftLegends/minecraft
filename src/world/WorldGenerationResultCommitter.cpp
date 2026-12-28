#include "../../src/world/WorldGenerationResultCommitter.hpp"
#include "../../src/diagnostics/RuntimeAnalytics.hpp"
#include "../../Libft/Modules/Basic/limits.hpp"
#include <algorithm>
#include <cstdio>
#if defined(LIBFT_ENABLE_ANALYTICS)
# include <chrono>
#endif

namespace
{
	/* Keep result ownership transfer and deferred generated edits bounded on
	 * the gameplay thread. A completed worker result remains queued when the
	 * budget is exhausted and is committed on a later frame. */
	static const int32_t WORLD_STREAM_MAX_COMMITS_PER_FRAME = 1;
	static const int32_t WORLD_STREAM_MAX_INTERACTIVE_COMMITS_PER_FRAME = 4;
	static const int32_t WORLD_STREAM_MAX_SUPERSEDED_REMESHES_PER_FRAME = 32;
	static const uint64_t WORLD_STREAM_TERRAIN_COMMIT_INTERVAL_DURING_EDIT = 4U;
	static const uint32_t WORLD_STREAM_DEFERRED_EDIT_BUDGET_MS = 1U;

	static int32_t publish_chunk_read_state(WorldChunk &chunk) noexcept
	{
		const int32_t scope_error = RuntimeAnalytics::begin_scope(
			RuntimeAnalyticsScope::CHUNK_READ_STATE_PUBLISH);
		const int32_t publish_error = chunk.publish_read_state();
		if (scope_error == FT_ERR_SUCCESS)
			(void)RuntimeAnalytics::end_scope();
		return (publish_error);
	}

#if defined(LIBFT_ENABLE_ANALYTICS)
	static void mesh_light_range(const chunk_mesh &mesh, uint8_t *minimum,
		uint8_t *maximum, std::size_t *nonzero) noexcept
	{
		uint8_t min_value = 255U;
		uint8_t max_value = 0U;
		std::size_t nonzero_count = 0U;
		for (std::size_t index = 0U; index < mesh.vertices.size(); ++index)
		{
			const uint8_t value = mesh.vertices[index].packed_light;
			if (value < min_value)
				min_value = value;
			if (value > max_value)
				max_value = value;
			if (value != 0U)
				nonzero_count += 1U;
		}
		if (mesh.vertices.empty())
			min_value = 0U;
		*minimum = min_value;
		*maximum = max_value;
		*nonzero = nonzero_count;
	}
#endif

#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
	static bool mesh_has_nonzero_light(const chunk_mesh &mesh) noexcept
	{
		for (std::size_t index = 0U; index < mesh.vertices.size(); ++index)
		{
			if (mesh.vertices[index].packed_light != 0U)
				return (true);
		}
		return (false);
	}
#endif

	static uint16_t incremental_light_cell_index(
		const WorldGenerationPipeline::IncrementalLightDelta &delta) noexcept
	{
		return (static_cast<uint16_t>((delta.local_y() & 15U) * 256U
			+ delta.local_z() * 16U + delta.local_x()));
	}

	/* Only a uniform section can allocate on a write. Stage those transitions
	 * before the mesh or live light changes. Already allocated sections can
	 * receive their deltas directly after the mesh transfer succeeds. */
	static int32_t prepare_incremental_light_sections(
		const voxel_light_chunk &current,
		const std::vector<WorldGenerationPipeline::IncrementalLightDelta> &deltas,
		voxel_light_section prepared[16], bool prepared_valid[16]) noexcept
	{
		std::fill_n(prepared_valid, 16U, false);
		for (const auto &delta : deltas)
		{
			const auto section_index = static_cast<uint8_t>(delta.local_y() >> 4U);
			if (!prepared_valid[section_index])
			{
				const auto &source = current.get_section(section_index);
				if (source.is_uniform() == FT_FALSE
					|| source.get_uniform() == delta.packed_light())
					continue ;
				const int32_t error_code = prepared[section_index].initialize(
					source.get_uniform());
				if (error_code != FT_ERR_SUCCESS)
					return (error_code);
				prepared_valid[section_index] = true;
			}
			const int32_t error_code = prepared[section_index].set(
				incremental_light_cell_index(delta), delta.packed_light());
			if (error_code != FT_ERR_SUCCESS)
			return (error_code);
		}
		return (FT_ERR_SUCCESS);
	}

	static void commit_incremental_light_sections(voxel_light_chunk &destination,
		const std::vector<WorldGenerationPipeline::IncrementalLightDelta> &deltas,
		voxel_light_section prepared[16], const bool prepared_valid[16]) noexcept
	{
		for (const auto &delta : deltas)
		{
			const auto index = static_cast<uint8_t>(delta.local_y() >> 4U);
			if (!prepared_valid[index])
				(void)destination.get_section(index).set(
					incremental_light_cell_index(delta), delta.packed_light());
		}
		for (uint8_t index = 0U; index < 16U; ++index)
		{
			if (prepared_valid[index])
			{
				/* Preparation completed all allocations.  Moving a section only
				 * releases the old section and transfers the prepared storage; it
				 * cannot fail or expose an intermediate live value. */
				(void)destination.get_section(index).move(prepared[index]);
			}
		}
	}

}

WorldGenerationResultCommitter::WorldGenerationResultCommitter()
{
}

WorldGenerationResultCommitter::WorldGenerationResultCommitter(const WorldGenerationResultCommitter &other)
{
	(void)other;
}

WorldGenerationResultCommitter::~WorldGenerationResultCommitter()
{
}

WorldGenerationResultCommitter &WorldGenerationResultCommitter::operator=(const WorldGenerationResultCommitter &other)
{
	(void)other;
	return (*this);
}

int32_t WorldGenerationResultCommitter::move_mesh(chunk_mesh &destination,
	chunk_mesh &source) noexcept
{
	int32_t error_code;

	error_code = destination.vertices.move(source.vertices);
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	error_code = destination.indices.move(source.indices);
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	error_code = destination.solid_indices.move(source.solid_indices);
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	error_code = destination.water_indices.move(source.water_indices);
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	destination.bounds = source.bounds;
	destination.occupied_bounds = source.occupied_bounds;
	destination.has_occupied_bounds = source.has_occupied_bounds;
	return (FT_ERR_SUCCESS);
}

int32_t WorldGenerationResultCommitter::commit_remesh_result(World &world,
	WorldGenerationPipeline::Result &result) noexcept
{
	WorldChunk *chunk;
	chunk_mesh replacement_mesh;
	int32_t error_code;
	bool geometry_only;
	bool geometry_final;
	bool dependency_geometry_stale;
	bool dependency_stale;
	bool pending_stale;
	bool revision_stale;
	bool compact_incremental_patch;
	std::shared_ptr<WorldChunkReadState> prepared_read_state;
	voxel_light_section prepared_incremental_sections[16];
	bool prepared_incremental_sections_valid[16];
#if defined(LIBFT_ENABLE_ANALYTICS)
	const auto commit_start = std::chrono::steady_clock::now();
	std::chrono::steady_clock::time_point phase_start;
	uint64_t replacement_move_us;
	uint64_t retired_move_us;
	uint64_t destination_initialize_us;
	uint64_t destination_move_us;
	uint64_t light_move_us;
#endif
	world.chunk_streamer.remesh_scanned_cells_ += result.light_scanned_cells;
	world.chunk_streamer.remesh_propagated_cells_ +=
		result.light_propagated_cells;
	if (result.light_queue_peak > world.chunk_streamer.remesh_light_queue_peak_)
		world.chunk_streamer.remesh_light_queue_peak_ = result.light_queue_peak;
	world.chunk_streamer.remesh_completed_count_ += 1U;
	geometry_only = (result.stage_mask
		& WorldGenerationPipeline::Result::STAGE_GEOMETRY_ONLY) != 0U;
	geometry_final = (result.stage_mask
		& WorldGenerationPipeline::Result::STAGE_GEOMETRY_FINAL) != 0U;
	compact_incremental_patch = result.incremental_light != FT_FALSE
		&& result.incremental_light_deltas_complete != FT_FALSE;
	dependency_stale = false;
	dependency_geometry_stale = false;
	pending_stale = false;
	revision_stale = false;

	chunk = world.find_chunk_mutable(result.chunk_x, result.chunk_z);
	if (result.dependency_valid != FT_FALSE)
	{
		const WorldChunk *dependency = world.find_chunk(
			result.dependency_chunk_x, result.dependency_chunk_z);
		dependency_geometry_stale = dependency == nullptr || !dependency->initialized
			|| dependency->voxel_revision != result.dependency_voxel_revision
			|| dependency->content_version != result.dependency_content_version;
		dependency_stale = dependency_geometry_stale
			|| dependency->light_revision != result.dependency_light_revision
			|| dependency->light_input_version != result.dependency_light_input_version;
	}
	if (chunk == nullptr || !chunk->initialized)
		revision_stale = true;
	else
	{
		pending_stale = chunk->pending_mesh_request_id != result.request_id;
		revision_stale = chunk->voxel_revision != result.voxel_revision
			|| chunk->light_revision != result.light_revision
			|| chunk->content_version != result.content_version
			|| chunk->light_input_version != result.light_input_version;
	}
	/* Boundary relighting may leave a completed first preview queued. It can
	 * still show the current voxels using its previously published light. */
	const bool preview_needs_relight = chunk != nullptr && chunk->initialized
		&& !pending_stale && revision_stale && !dependency_geometry_stale
		&& geometry_only && !geometry_final && result.interactive_remesh != FT_FALSE
		&& chunk->last_mesh_publication_voxel_revision != chunk->voxel_revision
		&& chunk->voxel_revision == result.voxel_revision
		&& chunk->content_version == result.content_version
		&& chunk->pending_mesh_request_light_input_version == result.light_input_version
		&& chunk->light_input_version != result.light_input_version;
	if ((dependency_stale || pending_stale || revision_stale) && !preview_needs_relight)
	{
		world.chunk_streamer.stale_result_count_ += 1U;
		world.chunk_streamer.stale_remesh_result_count_ += 1U;
		if (dependency_stale)
			world.chunk_streamer.stale_remesh_dependency_count_ += 1U;
		if (pending_stale)
			world.chunk_streamer.stale_remesh_pending_count_ += 1U;
		if (revision_stale)
			world.chunk_streamer.stale_remesh_revision_count_ += 1U;
#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		if (chunk != nullptr && chunk->initialized
			&& (dependency_stale
				|| chunk->light_revision != result.light_revision)
			&& world.chunk_streamer.stale_remesh_result_count_ % 64U == 0U)
		{
			std::fprintf(stderr,
				"[WorldGen] stale light result request="
				FT_UINT64_DECIMAL_FORMAT " chunk=(%d,%d) result_light="
				FT_UINT64_DECIMAL_FORMAT " current_light="
				FT_UINT64_DECIMAL_FORMAT " dependency_stale=%d\n",
				result.request_id,
				result.chunk_x, result.chunk_z,
				result.light_revision, chunk->light_revision,
				dependency_stale ? 1 : 0);
		}
#endif
		if (chunk != nullptr && chunk->initialized
			&& chunk->pending_mesh_request_id == result.request_id)
		{
			chunk->clear_pending_remesh_request();
			chunk->mesh_dirty = true;
			if (dependency_stale)
				chunk->set_light_dependency(result.dependency_chunk_x,
					result.dependency_chunk_z);
			/* The stale result has no authority to describe the replacement
			 * request.  Leave scheduling to the dirty/priority queues so a newer
			 * edit's incremental light seeds cannot be replaced by an empty full
			 * remesh notification. */
		}
		return (FT_ERR_SUCCESS);
	}
	/* Both geometry stages use a revision-checked, previously published field.
	 * The preview deliberately precedes the relight for this voxel revision.
	 * A final geometry-only result also requires the field to be current. */
	if (geometry_only && (!chunk->light_buffer_is_valid()
		|| !chunk->light_ready_for_render
		|| (geometry_final && !chunk->light_is_current())))
	{
		chunk->clear_pending_remesh_request();
		chunk->mesh_dirty = true;
		return (FT_ERR_SUCCESS);
	}
#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
	const bool old_light_valid = chunk->light_buffer_is_valid();
#endif
#if defined(DEBUG)
	if (!geometry_only && !geometry_final
		&& result.incremental_light == FT_FALSE
		&& chunk->voxel_revision > 1U)
		std::fprintf(stderr,
			"[WorldGen] non-incremental edited remesh request=%llu "
			"chunk=(%d,%d) voxel=%llu content=%u light_input=%u "
			"interactive=%d pending=%llu\n",
			static_cast<unsigned long long>(result.request_id), result.chunk_x,
			result.chunk_z,
			static_cast<unsigned long long>(chunk->voxel_revision),
			static_cast<unsigned int>(result.content_version),
			static_cast<unsigned int>(result.light_input_version),
			result.interactive_remesh != FT_FALSE ? 1 : 0,
			static_cast<unsigned long long>(chunk->pending_mesh_request_id));
#endif
	if (result.error_code != FT_ERR_SUCCESS || result.mesh == nullptr
		|| (!geometry_only && !geometry_final && result.light == nullptr
			&& !compact_incremental_patch))
	{
		if (result.error_code == FT_ERR_INVALID_STATE)
			world.chunk_streamer.remesh_canceled_count_ += 1U;
		/* A result can finish after its chunk was evicted or its slot was
		 * reused.  The stale-result path above intentionally leaves no live
		 * chunk to repair; do not dereference that absent slot here. */
		if (chunk == nullptr || !chunk->initialized)
			return (FT_ERR_SUCCESS);
		chunk->clear_pending_remesh_request();
		chunk->mesh_dirty = true;
		/* Retry through the normal scheduler.  If this was an edit, its priority
		 * entry still owns the incremental seed; manufacturing a seedless entry
		 * here would force a full relight on the next pass. */
		return (FT_ERR_SUCCESS);
	}
	/* Validate the complete incremental delta before replacing the mesh or
	 * touching the live light buffer.  Applying the list while discovering an
	 * invalid coordinate would otherwise leave a prefix of the frontier visible
	 * and the chunk in a partially updated light state. */
	if (!geometry_only && !geometry_final
		&& result.incremental_light != FT_FALSE
		&& result.incremental_light_deltas_complete != FT_FALSE)
	{
		for (const WorldGenerationPipeline::IncrementalLightDelta &delta
			: result.incremental_light_deltas)
		{
			if (delta.local_x() >= GAME_VOXEL_CHUNK_WIDTH
				|| delta.local_y() >= GAME_VOXEL_CHUNK_HEIGHT
				|| delta.local_z() >= GAME_VOXEL_CHUNK_DEPTH)
			{
				chunk->clear_pending_remesh_request();
				chunk->mesh_dirty = true;
				return (FT_ERR_INVALID_ARGUMENT);
			}
		}
		if (!chunk->light_buffer_is_valid())
		{
			chunk->clear_pending_remesh_request();
			chunk->mesh_dirty = true;
			return (FT_ERR_INVALID_STATE);
		}
		error_code = prepare_incremental_light_sections(chunk->light,
			result.incremental_light_deltas, prepared_incremental_sections,
			prepared_incremental_sections_valid);
		if (error_code == FT_ERR_SUCCESS
			&& (result.published_light_samples != nullptr
				|| result.incremental_light_deltas.empty()))
		{
			error_code = chunk->prepare_read_state_after_light_patch(
				result.published_light_samples, prepared_read_state);
			if (error_code == FT_ERR_NOT_FOUND)
				error_code = FT_ERR_SUCCESS;
		}
		if (error_code != FT_ERR_SUCCESS)
		{
			chunk->clear_pending_remesh_request();
			chunk->mesh_dirty = true;
			return (error_code);
		}
	}
	else if (!geometry_only && !geometry_final && result.published_light_samples)
	{
		error_code = chunk->prepare_read_state_after_light_patch(
			result.published_light_samples, prepared_read_state);
		if (error_code != FT_ERR_SUCCESS && error_code != FT_ERR_NOT_FOUND)
		{
			chunk->clear_pending_remesh_request();
			chunk->mesh_dirty = true;
			return (error_code);
		}
	}
	/* The geometry-only result uses the last valid light snapshot. Publishing
	 * it removes the block immediately without exposing a black mesh. The
	 * request remains pending until the final light-aware result arrives. */
	error_code = chunk_mesh_initialize(replacement_mesh);
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	#if defined(LIBFT_ENABLE_ANALYTICS)
	phase_start = std::chrono::steady_clock::now();
	#endif
	error_code = WorldGenerationResultCommitter::move_mesh(replacement_mesh,
		*result.mesh);
	#if defined(LIBFT_ENABLE_ANALYTICS)
	replacement_move_us = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::microseconds>(std::chrono::steady_clock::now()
			- phase_start).count());
	phase_start = std::chrono::steady_clock::now();
	#endif
	if (error_code != FT_ERR_SUCCESS)
	{
		if (chunk_mesh_destroy(replacement_mesh) != FT_ERR_SUCCESS)
			return (FT_ERR_NO_MEMORY);
		return (error_code);
	}
	/* The worker's emptied holder can carry the old mesh back for cleanup. */
	error_code = WorldGenerationResultCommitter::move_mesh(*result.mesh,
		chunk->mesh);
	#if defined(LIBFT_ENABLE_ANALYTICS)
	retired_move_us = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::microseconds>(std::chrono::steady_clock::now()
			- phase_start).count());
	phase_start = std::chrono::steady_clock::now();
	#endif
	if (error_code != FT_ERR_SUCCESS)
	{
		if (chunk_mesh_destroy(replacement_mesh) != FT_ERR_SUCCESS)
			return (FT_ERR_NO_MEMORY);
		return (error_code);
	}
	error_code = chunk_mesh_initialize(chunk->mesh);
	#if defined(LIBFT_ENABLE_ANALYTICS)
	destination_initialize_us = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - phase_start).count());
	phase_start = std::chrono::steady_clock::now();
	#endif
	if (error_code != FT_ERR_SUCCESS)
	{
		(void)WorldGenerationResultCommitter::move_mesh(chunk->mesh,
			*result.mesh);
		if (chunk_mesh_destroy(replacement_mesh) != FT_ERR_SUCCESS)
			return (FT_ERR_NO_MEMORY);
		return (error_code);
	}
	error_code = WorldGenerationResultCommitter::move_mesh(chunk->mesh,
		replacement_mesh);
	#if defined(LIBFT_ENABLE_ANALYTICS)
	destination_move_us = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::microseconds>(std::chrono::steady_clock::now()
			- phase_start).count());
	phase_start = std::chrono::steady_clock::now();
	#endif
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	if (!geometry_only)
	{
		chunk->clear_pending_remesh_request();
		if (result.incremental_light != FT_FALSE)
		{
			/* Incremental workers carry a complete light view so mesh generation
			 * can use a consistent snapshot, but the authoritative live buffer
			 * must not be replaced wholesale.  Merge only the cells changed by
			 * the bounded frontier.  This keeps unrelated light values and the
			 * previous frame's visible lighting intact while an edge update is
			 * being published. */
			error_code = FT_ERR_SUCCESS;
			if (result.incremental_light_deltas_complete != FT_FALSE)
			{
				commit_incremental_light_sections(chunk->light,
					result.incremental_light_deltas,
					prepared_incremental_sections,
					prepared_incremental_sections_valid);
				error_code = FT_ERR_SUCCESS;
			}
			else
				error_code = chunk->light.move(*result.light);
		}
		else
			error_code = chunk->light.move(*result.light);
		if (error_code != FT_ERR_SUCCESS)
			return (error_code);
		chunk->light_version = result.content_version;
		chunk->computed_light_input_version = result.light_input_version;
		chunk->light_ready_for_render = true;
		chunk->last_light_remesh_incremental = result.incremental_light;
		if (result.incremental_light != FT_FALSE)
		{
			chunk->last_incremental_light_content_version =
				result.content_version;
			chunk->last_incremental_light_voxel_revision =
				result.voxel_revision;
		}
		if (result.incremental_light != FT_FALSE)
			chunk->incremental_light_protection_until_frame =
				world.chunk_streamer.stream_frame_ + 4U;
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		if (old_light_valid && !chunk->light_buffer_is_valid())
			std::fprintf(stderr,
				"[WorldLight] remesh invalidated live light chunk=(%d,%d) "
				"request=%llu incremental=%d result_light=%s\n",
				chunk->chunk_x, chunk->chunk_z,
				static_cast<unsigned long long>(result.request_id),
				result.incremental_light != FT_FALSE ? 1 : 0,
				result.light == nullptr ? "null" : "present");
	#endif
	#if defined(DEBUG)
		std::fprintf(stderr,
			"[WorldGen] remesh light commit request=%llu chunk=(%d,%d) "
			"incremental=%d geometry_only=%d geometry_final=%d\n",
			static_cast<unsigned long long>(result.request_id), result.chunk_x,
			result.chunk_z, result.incremental_light != FT_FALSE ? 1 : 0,
			geometry_only ? 1 : 0, geometry_final ? 1 : 0);
		#endif
	}
	#if defined(LIBFT_ENABLE_ANALYTICS)
	light_move_us = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::microseconds>(std::chrono::steady_clock::now()
			- phase_start).count());
	if (world.chunk_streamer.stream_frame_ % 120U == 0U
		&& replacement_move_us + retired_move_us + destination_initialize_us
		+ destination_move_us + light_move_us >= 8000U)
		std::fprintf(stderr,
			"[Analytics][World] remesh_commit_parts chunk=(%d,%d) "
			"total_us=" FT_UINT64_DECIMAL_FORMAT " replacement_move_us="
			FT_UINT64_DECIMAL_FORMAT " retired_move_us="
			FT_UINT64_DECIMAL_FORMAT " destination_initialize_us="
			FT_UINT64_DECIMAL_FORMAT " destination_move_us="
			FT_UINT64_DECIMAL_FORMAT " light_move_us="
			FT_UINT64_DECIMAL_FORMAT "\n", result.chunk_x, result.chunk_z,
			static_cast<uint64_t>(std::chrono::duration_cast<
				std::chrono::microseconds>(std::chrono::steady_clock::now()
					- commit_start).count()),
			replacement_move_us, retired_move_us, destination_initialize_us,
			destination_move_us, light_move_us);
	#endif
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	if (!geometry_only)
	{
		if (result.incremental_light != FT_FALSE)
			world.chunk_streamer.remesh_incremental_completed_count_ += 1U;
		else
			world.chunk_streamer.remesh_full_completed_count_ += 1U;
	}
	else
		world.chunk_streamer.remesh_geometry_only_count_ += 1U;
	chunk->mesh_revision += 1U;
	chunk->mesh_dirty = geometry_only && !geometry_final;
	chunk->last_mesh_publication_interactive = result.interactive_remesh;
	chunk->record_mesh_publication(result.voxel_revision);
	const bool waits_for_light = preview_needs_relight || (result.stage_mask
		& WorldGenerationPipeline::Result::STAGE_GEOMETRY_WAIT_FOR_LIGHT) != 0U;
	if (preview_needs_relight && chunk->remesh_cancellation_token != nullptr)
		chunk->remesh_cancellation_token->fetch_add(1U, std::memory_order_acq_rel);
	if (waits_for_light)
		chunk->clear_pending_remesh_request();
	if (!geometry_only || geometry_final)
	{
		chunk->clear_pending_remesh_request();
		chunk->clear_light_dependency();
	}
	world.mark_geometry_changed();
	if (!geometry_only)
	{
		if (prepared_read_state != nullptr)
		{
			const int32_t scope_error = RuntimeAnalytics::begin_scope(
				RuntimeAnalyticsScope::CHUNK_READ_STATE_PUBLISH);
			chunk->commit_prepared_read_state(prepared_read_state,
				result.incremental_light ? result.changed_light_faces : 0x0FU);
			if (scope_error == FT_ERR_SUCCESS)
				(void)RuntimeAnalytics::end_scope();
		}
		else
			error_code = publish_chunk_read_state(*chunk);
		if (error_code != FT_ERR_SUCCESS)
			return (error_code);
	}
	if (!chunk->mesh_dirty || (waits_for_light && result.dependency_valid != FT_FALSE))
	{
		/* The final result passed the request and revision gates. Retire its
		 * priority entry with publication so clean chunks cannot still look
		 * queued while the submission cadence is waiting for another frame. */
		WorldChunkStreamer &streamer = world.chunk_streamer;
		const auto entry = std::find_if(streamer.priority_remeshes_.begin(),
			streamer.priority_remeshes_.end(),
			[&result](const WorldChunkStreamer::RemeshPriority &priority)
			{
				return (priority.chunk_x == result.chunk_x
					&& priority.chunk_z == result.chunk_z);
			});
		if (entry != streamer.priority_remeshes_.end() && chunk->mesh_dirty)
		{
			/* The face is visible. Keep the priority entry for the final
			 * geometry refresh once the source light becomes current. */
			entry->incremental_old_block_id = entry->incremental_new_block_id;
		}
		else if (entry != streamer.priority_remeshes_.end())
		{
			streamer.priority_remeshes_.erase(entry);
			streamer.priority_remesh_pending_ = !streamer.priority_remeshes_.empty();
			if (streamer.priority_remesh_pending_)
			{
				const auto &next = streamer.priority_remeshes_.front();
				streamer.priority_remesh_chunk_x_ = next.chunk_x;
				streamer.priority_remesh_chunk_z_ = next.chunk_z;
			}
		}
	}
	if (!geometry_only)
		world.chunk_streamer.invalidate_boundary_receivers(result);
	#if defined(DEBUG)
	if (chunk->voxel_revision > 1U
		&& world.chunk_streamer.remesh_completed_count_ % 64U == 0U)
		std::fprintf(stderr,
			"[RendererTrace] remesh committed chunk=(%d,%d) voxel="
			FT_UINT64_DECIMAL_FORMAT " mesh=" FT_UINT64_DECIMAL_FORMAT
			" light=" FT_UINT64_DECIMAL_FORMAT "\n",
			chunk->chunk_x, chunk->chunk_z,
			chunk->voxel_revision, chunk->mesh_revision, chunk->light_revision);
	#endif
	return (FT_ERR_SUCCESS);
}

void WorldGenerationResultCommitter::populate_chunk_slot(WorldChunk &slot,
	const WorldGenerationPipeline::Result &result,
	uint64_t geometry_revision) noexcept
{
	slot.chunk_x = result.chunk_x;
	slot.chunk_z = result.chunk_z;
	slot.world_x = result.chunk_x * GAME_VOXEL_CHUNK_WIDTH;
	slot.world_z = result.chunk_z * GAME_VOXEL_CHUNK_DEPTH;
	slot.initialized = true;
	/* The world geometry revision is unique across slot reuse and pipeline
	 * resets. Keep it in the renderer-visible identity so reloading the same
	 * coordinates cannot be mistaken for the old GPU mesh. */
	slot.mesh_revision = geometry_revision == 0U ? 1U : geometry_revision;
	slot.voxel_revision = result.loaded_from_terrain_store
		? std::max<uint64_t>(1U, slot.chunk.get_revision()) : 1U;
	slot.light_revision = 1U;
	slot.content_version = 1U;
	slot.light_version = 1U;
	slot.light_input_version = 1U;
	slot.computed_light_input_version = 1U;
	slot.last_mesh_publication_interactive = FT_FALSE;
	slot.record_mesh_publication(slot.voxel_revision);
	slot.last_light_remesh_incremental = FT_FALSE;
	slot.last_incremental_light_content_version = 0U;
	slot.last_incremental_light_voxel_revision = 0U;
	slot.clear_pending_remesh_request();
	slot.mesh_dirty = true;
}

int32_t WorldGenerationResultCommitter::create_chunk_from_stream_result(WorldChunkStreamer &streamer,
	World &world, WorldGenerationPipeline::Result &result,
	WorldChunkStreamer::StreamCandidate &candidate) noexcept
{
	WorldChunk *slot;
	int32_t error_code;
	int32_t cleanup_error;
	const bool fluid_state_changed = result.stream_fluid_changed;
#if defined(LIBFT_ENABLE_ANALYTICS)
	std::chrono::steady_clock::time_point phase_start;
	uint64_t transfer_us;
	uint64_t index_us;
	uint64_t deferred_us;
	uint64_t neighbor_us;
#endif

	slot = WorldChunkStore::find_free_chunk_slot(world.chunks,
			world.chunk_count);
	if (slot == nullptr)
	{
		candidate.state = WorldChunkStreamer::CANDIDATE_FAILED_RETRYABLE;
		candidate.last_error = FT_ERR_NO_MEMORY;
		candidate.retry_frames = 1;
		return (FT_ERR_SUCCESS);
	}
	#if defined(LIBFT_ENABLE_ANALYTICS)
	phase_start = std::chrono::steady_clock::now();
	#endif
	if (slot->chunk.move(result.chunk->chunk) != FT_ERR_SUCCESS
		|| slot->light.move(result.chunk->light) != FT_ERR_SUCCESS
		|| chunk_mesh_initialize(slot->mesh) != FT_ERR_SUCCESS
		|| WorldGenerationResultCommitter::move_mesh(slot->mesh,
			result.chunk->mesh) != FT_ERR_SUCCESS)
	{
		/* The slot is not marked initialized until the complete payload has
		 * transferred, so WorldChunk::destroy() would otherwise skip cleanup of
		 * a voxel chunk moved before the mesh failed. */
		cleanup_error = chunk_mesh_destroy(slot->mesh);
		error_code = slot->chunk.destroy();
		if (cleanup_error == FT_ERR_SUCCESS)
			cleanup_error = error_code;
		slot->reset_coordinates();
		candidate.state = WorldChunkStreamer::CANDIDATE_FAILED_RETRYABLE;
		candidate.last_error = cleanup_error == FT_ERR_SUCCESS
			? FT_ERR_NO_MEMORY : cleanup_error;
		candidate.retry_frames = 1;
		return (FT_ERR_SUCCESS);
	}
	#if defined(LIBFT_ENABLE_ANALYTICS)
	transfer_us = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::microseconds>(std::chrono::steady_clock::now()
			- phase_start).count());
	phase_start = std::chrono::steady_clock::now();
	#endif
	world.loaded_chunk_count += 1;
	world.mark_geometry_changed();
	/* The generation worker publishes a mesh paired with its completed local
	 * light field.  Preserve that readiness through the slot transfer so the
	 * renderer can use the baseline immediately while border refinement runs. */
	slot->light_ready_for_render = result.chunk->light_ready_for_render;
	WorldGenerationResultCommitter::populate_chunk_slot(*slot, result,
		world.geometry_revision);
	slot->read_state = std::move(result.chunk->read_state);
	ft_memcpy(slot->boundary_source_light_max,
		result.chunk->boundary_source_light_max,
		sizeof(slot->boundary_source_light_max));
	ft_memcpy(slot->boundary_target_has_transparent,
		result.chunk->boundary_target_has_transparent,
		sizeof(slot->boundary_target_has_transparent));
	#if defined(LIBFT_ENABLE_ANALYTICS)
	const bool sample_commit = streamer.stream_frame_ % 120U == 0U;
	if (sample_commit && world.loaded_chunk_count <= 16)
	{
		uint8_t light_min;
		uint8_t light_max;
		std::size_t light_nonzero;
		mesh_light_range(slot->mesh, &light_min, &light_max, &light_nonzero);
		std::fprintf(stderr,
			"[Analytics][World] generated_mesh_light chunk=(%d,%d) "
			"vertices=" FT_UINT64_DECIMAL_FORMAT " min=%u max=%u nonzero=%zu ready=%d\n",
			slot->chunk_x, slot->chunk_z, slot->mesh.vertices.size(),
			static_cast<unsigned int>(light_min),
			static_cast<unsigned int>(light_max), light_nonzero,
			slot->light_ready_for_render ? 1 : 0);
	}
	#endif
	if (fluid_state_changed)
	{
		slot->voxel_revision = result.chunk->voxel_revision;
		slot->content_version = result.chunk->content_version;
		slot->light_input_version = result.chunk->light_input_version;
		slot->record_mesh_publication(result.voxel_revision);
	}
	error_code = FT_ERR_SUCCESS;
	if (slot->read_state == nullptr)
		error_code = publish_chunk_read_state(*slot);
	if (error_code != FT_ERR_SUCCESS)
	{
		slot->destroy();
		world.loaded_chunk_count -= 1;
		candidate.state = WorldChunkStreamer::CANDIDATE_FAILED_RETRYABLE;
		candidate.last_error = error_code;
		candidate.retry_frames = 1;
		return (FT_ERR_SUCCESS);
	}
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
	if (slot->light_ready_for_render
		&& slot->mesh.has_occupied_bounds != FT_FALSE
		&& !mesh_has_nonzero_light(slot->mesh))
	{
		std::fprintf(stderr,
			"[WorldGen] zero-light generated publication chunk=(%d,%d) "
			"content=%u light=%u input=%u computed=%u vertices="
			FT_UINT64_DECIMAL_FORMAT "\n",
			slot->chunk_x, slot->chunk_z, slot->content_version,
			slot->light_version, slot->light_input_version,
			slot->computed_light_input_version, slot->mesh.vertices.size());
	}
	#endif
	world.register_chunk_index(*slot);
	if (fluid_state_changed)
	{
		world.mark_geometry_changed();
		streamer.mark_remesh_dirty(*slot);
		const int32_t remesh_result = streamer.queue_chunk_remesh(*slot);
		if (remesh_result != FT_ERR_SUCCESS && remesh_result != FT_ERR_FULL)
			streamer.prioritize_chunk_remesh(slot->chunk_x, slot->chunk_z);
	}
	#if defined(LIBFT_ENABLE_ANALYTICS)
	index_us = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::microseconds>(std::chrono::steady_clock::now()
			- phase_start).count());
	phase_start = std::chrono::steady_clock::now();
	#endif
	candidate.state = WorldChunkStreamer::CANDIDATE_READY;
	candidate.retry_count = 0U;
	candidate.retry_frames = 0;
	candidate.last_error = FT_ERR_SUCCESS;
	candidate.queued_frame = 0U;
	streamer.stream_progress_frame_ = streamer.stream_frame_;
	streamer.deferred_edits_.insert(streamer.deferred_edits_.end(),
		result.deferred_edits.begin(), result.deferred_edits.end());
	if (!result.deferred_edits.empty())
	{
		if (streamer.deferred_edits_sorted_)
		streamer.deferred_sorted_end_ = streamer.deferred_edits_.size()
				- result.deferred_edits.size();
		streamer.deferred_edits_sorted_ = false;
	}
	#if defined(LIBFT_ENABLE_ANALYTICS)
	deferred_us = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::microseconds>(std::chrono::steady_clock::now()
			- phase_start).count());
	phase_start = std::chrono::steady_clock::now();
	#endif
	/* Generation solves only local light. The last arrival may never get
	 * another notification, so its first queued mesh must include existing
	 * neighbours. Keep the local mesh drawable while the worker refines it. */
	if (slot->light_is_current()
		&& (world.find_chunk(result.chunk_x - 1, result.chunk_z) != nullptr
			|| world.find_chunk(result.chunk_x + 1, result.chunk_z) != nullptr
			|| world.find_chunk(result.chunk_x, result.chunk_z - 1) != nullptr
			|| world.find_chunk(result.chunk_x, result.chunk_z + 1) != nullptr))
		streamer.mark_remesh_dirty(*slot, FT_TRUE);
	streamer.mark_neighbor_remeshes(result.chunk_x, result.chunk_z, false, true);
	error_code = FT_ERR_SUCCESS;
	#if defined(LIBFT_ENABLE_ANALYTICS)
	neighbor_us = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::microseconds>(std::chrono::steady_clock::now()
			- phase_start).count());
	if (sample_commit && transfer_us + index_us + deferred_us + neighbor_us >= 8000U)
		std::fprintf(stderr,
			"[Analytics][World] commit_parts chunk=(%d,%d) transfer_us="
			FT_UINT64_DECIMAL_FORMAT " index_us=" FT_UINT64_DECIMAL_FORMAT
			" deferred_us=" FT_UINT64_DECIMAL_FORMAT " neighbor_us="
			FT_UINT64_DECIMAL_FORMAT "\n",
			result.chunk_x, result.chunk_z,
			transfer_us, index_us, deferred_us, neighbor_us);
	#endif
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	return (FT_ERR_SUCCESS);
}

int32_t WorldGenerationResultCommitter::commit_stream_result(WorldChunkStreamer &streamer,
	World &world, std::unique_ptr<WorldGenerationPipeline::Result> &owned_result) noexcept
{
	auto &result = *owned_result;
	WorldChunkStreamer::StreamCandidate *candidate;

	candidate = WorldChunkCandidateScanner::find_stream_candidate(streamer,
			result.chunk_x, result.chunk_z);
	if (candidate == nullptr || candidate->request_id != result.request_id
		|| candidate->relevance_epoch != result.relevance_epoch
		|| candidate->generation_revision != result.generation_revision
		|| result.world_epoch != streamer.world_epoch_
		|| result.relevance_epoch != streamer.stream_relevance_epoch_
		|| result.generation_revision != streamer.generation_revision_)
	{
		streamer.stale_result_count_ += 1U;
		streamer.stale_stream_result_count_ += 1U;
#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		if (streamer.stale_stream_result_count_ % 64U == 0U)
		{
			std::fprintf(stderr,
			"[WorldGen] stale result request=" FT_UINT64_DECIMAL_FORMAT
			" chunk=(%d,%d) candidate=%s candidate_request="
			FT_UINT64_DECIMAL_FORMAT " result_epoch="
			FT_UINT64_DECIMAL_FORMAT " candidate_epoch="
			FT_UINT64_DECIMAL_FORMAT
			" result_revision=%u candidate_revision=%u\n",
			result.request_id, result.chunk_x,
			result.chunk_z, candidate == nullptr ? "missing" : "mismatch",
			candidate == nullptr ? UINT64_C(0) : candidate->request_id,
			result.relevance_epoch,
			candidate == nullptr ? UINT64_C(0) : candidate->relevance_epoch,
			result.generation_revision,
			candidate == nullptr ? 0U : candidate->generation_revision);
		}
#endif
		return (FT_ERR_SUCCESS);
	}
	if (world.find_chunk(result.chunk_x, result.chunk_z) != nullptr)
	{
		candidate->state = WorldChunkStreamer::CANDIDATE_READY;
		return (FT_ERR_SUCCESS);
	}
	bool fluid_changed_now = false;
	if (result.error_code == FT_ERR_SUCCESS && result.chunk != nullptr)
	{
		if (!result.stream_fluid_changed)
			result.voxel_revision = result.chunk->voxel_revision;
		result.error_code = world.apply_fluid_state_to_chunk(*result.chunk, &fluid_changed_now);
		result.stream_fluid_changed |= fluid_changed_now;
	}
	/* Overrides can arrive while a write is in flight. Persist the private
	 * chunk again if needed, then publish only after that write completes. */
	if (result.error_code == FT_ERR_SUCCESS && result.chunk != nullptr
		&& world.terrain_chunk_store().is_initialized()
		&& (fluid_changed_now
			|| (!result.loaded_from_terrain_store && !result.stream_terrain_saved)))
	{
		const int32_t error = streamer.enqueue_stream_save(owned_result);
		if (error == FT_ERR_SUCCESS)
			return (FT_ERR_SUCCESS);
		result.error_code = error;
	}
	if (result.error_code != FT_ERR_SUCCESS || result.chunk == nullptr)
	{
		candidate->state = WorldChunkStreamer::CANDIDATE_FAILED_RETRYABLE;
		candidate->retry_count += 1U;
		candidate->last_error = result.error_code;
		candidate->retry_frames = 1 << std::min(candidate->retry_count, 6U);
		streamer.stream_last_error_ = result.error_code;
		streamer.stream_retryable_count_ += 1;
		return (FT_ERR_SUCCESS);
	}
	return (WorldGenerationResultCommitter::create_chunk_from_stream_result(streamer,
			world, result, *candidate));
}

int32_t WorldGenerationResultCommitter::commit(WorldChunkStreamer &streamer,
	World &world, std::unique_ptr<WorldGenerationPipeline::Result> &owned_result) noexcept
{
	auto &result = *owned_result;
	if (result.operation == WorldGenerationPipeline::WorldGenerationOperation::REGENERATE)
		return (WorldRegenerationResultApplier::commit(streamer, world,
				result));
	if (result.operation == WorldGenerationPipeline::WorldGenerationOperation::REMESH)
		return (WorldGenerationResultCommitter::commit_remesh_result(world,
				result));
	return (WorldGenerationResultCommitter::commit_stream_result(streamer,
			world, owned_result));
}

int32_t WorldGenerationResultCommitter::drain(WorldChunkStreamer &streamer,
	World &world, bool remesh_only) noexcept
{
	std::unique_ptr<WorldGenerationPipeline::Result> result;
	int32_t processed;
	int32_t superseded_remeshes;
	int32_t commit_limit;
	std::chrono::steady_clock::time_point deadline;
	int32_t error_code;
	int32_t analytics_error;
	int32_t poll_error;
	const bool prioritize_visible_edits = !remesh_only
		&& !world.revision_manager.regenerating();
	bool defer_terrain = false;
#if defined(DEBUG)
	std::size_t queued_before;
	std::size_t completed_before;
	std::size_t queued_after;
	std::size_t completed_after;
#endif
#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
	uint64_t last_poll_us;
	uint64_t last_cleanup_us;
	uint64_t last_commit_us;
	uint64_t drain_start_us;
#endif

	processed = 0;
	superseded_remeshes = 0;
	/* Superseded remeshes still go through commit for stale-result accounting.
	 * They get a separate budget because they cannot publish a mesh or change
	 * the active request. The shared deadline also bounds the cleanup work. */
	/* Checkpoint frames use the same budget so two ready border meshes can
	 * both reach the renderer while saving is in flight. */
	commit_limit = streamer.priority_remesh_pending_
		? WORLD_STREAM_MAX_INTERACTIVE_COMMITS_PER_FRAME
		: WORLD_STREAM_MAX_COMMITS_PER_FRAME;
	/* Give pending edits the publication budget and reserve regular frames
	 * for terrain progress. */
	if (prioritize_visible_edits && streamer.stream_frame_
		% WORLD_STREAM_TERRAIN_COMMIT_INTERVAL_DURING_EDIT != 0U)
	{
		for (const auto &priority : streamer.priority_remeshes_)
		{
			if (!priority.interactive)
				break ;
			const WorldChunk *chunk = world.find_chunk(priority.chunk_x, priority.chunk_z);
			if (chunk != nullptr && chunk->initialized && chunk->light_ready_for_render
				&& chunk->mesh_dirty
				&& chunk->last_mesh_publication_voxel_revision != chunk->voxel_revision)
			{
				defer_terrain = true;
				break ;
			}
		}
	}
#if defined(DEBUG)
	const bool sample_drain = streamer.stream_frame_ % 120U == 0U;
	queued_before = sample_drain ? streamer.generation_pipeline_.queued_count() : 0U;
	completed_before = sample_drain ? streamer.generation_pipeline_.completed_count() : 0U;
#endif
#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
	last_poll_us = 0U;
	last_cleanup_us = 0U;
	last_commit_us = 0U;
	drain_start_us = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
	deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
	while (processed < commit_limit
		&& superseded_remeshes < WORLD_STREAM_MAX_SUPERSEDED_REMESHES_PER_FRAME
		&& ((processed == 0 && superseded_remeshes == 0)
			|| std::chrono::steady_clock::now() < deadline))
	{
#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
		const auto poll_start = std::chrono::steady_clock::now();
#endif
		const bool save_busy = streamer.stream_save_busy();
		poll_error = streamer.generation_pipeline_.poll(result,
			remesh_only || defer_terrain || save_busy, false);
		if (poll_error == FT_ERR_NOT_FOUND && save_busy && !remesh_only && !defer_terrain)
		{
			result = streamer.poll_stream_save();
			if (result != nullptr)
				poll_error = FT_ERR_SUCCESS;
		}
#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
		last_poll_us = static_cast<uint64_t>(std::chrono::duration_cast<
			std::chrono::microseconds>(std::chrono::steady_clock::now()
				- poll_start).count());
#endif
		if (poll_error != FT_ERR_SUCCESS)
			break ;
		bool superseded_remesh = false;
		const WorldChunk *first_edit_mesh = nullptr;
		if (result->operation == WorldGenerationPipeline::WorldGenerationOperation::REMESH)
		{
			const WorldChunk *chunk = world.find_chunk(result->chunk_x, result->chunk_z);
			superseded_remesh = chunk == nullptr || !chunk->initialized
				|| chunk->pending_mesh_request_id != result->request_id;
			if (prioritize_visible_edits && !superseded_remesh
				&& result->interactive_remesh != FT_FALSE
				&& chunk->last_mesh_publication_voxel_revision != chunk->voxel_revision)
				first_edit_mesh = chunk;
		}
#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
		const uint64_t result_request_id = result->request_id;
		const int32_t result_chunk_x = result->chunk_x;
		const int32_t result_chunk_z = result->chunk_z;
		const std::size_t result_deferred_count = result->deferred_edits.size();
		const uint8_t result_operation =
			static_cast<uint8_t>(result->operation);
		const uint64_t result_generation_ns =
			result->generation_duration_nanoseconds;
		const uint64_t result_mesh_ns = result->mesh_duration_nanoseconds;
		const auto commit_start = std::chrono::steady_clock::now();
#endif
		analytics_error = RuntimeAnalytics::begin_scope(
			RuntimeAnalyticsScope::WORLD_STREAM_COMMIT);
		if (analytics_error != FT_ERR_SUCCESS)
			std::fprintf(stderr,
				"Analytics: stream commit scope start failed (%d)\n",
				analytics_error);
		error_code = WorldGenerationResultCommitter::commit(streamer, world, result);
		analytics_error = RuntimeAnalytics::end_scope();
		if (analytics_error != FT_ERR_SUCCESS)
			std::fprintf(stderr,
				"Analytics: stream commit scope end failed (%d)\n",
				analytics_error);
#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
		const uint64_t commit_us = static_cast<uint64_t>(
			std::chrono::duration_cast<std::chrono::microseconds>(
				std::chrono::steady_clock::now() - commit_start).count());
		if (commit_us >= 16000U)
			std::fprintf(stderr,
				"[Analytics][World] slow commit request="
				FT_UINT64_DECIMAL_FORMAT " operation=%u chunk=(%d,%d) "
				"deferred_edits=%zu duration_us="
				FT_UINT64_DECIMAL_FORMAT "\n",
				result_request_id,
				static_cast<unsigned int>(result_operation), result_chunk_x,
				result_chunk_z, result_deferred_count,
				commit_us);
		if (result_generation_ns + result_mesh_ns >= 8000000U
			&& result_request_id % 32U == 0U)
			std::fprintf(stderr,
				"[Analytics][World] slow worker request="
				FT_UINT64_DECIMAL_FORMAT " chunk=(%d,%d) generation_us="
				FT_UINT64_DECIMAL_FORMAT " mesh_us="
				FT_UINT64_DECIMAL_FORMAT "\n",
				result_request_id,
				result_chunk_x, result_chunk_z,
				result_generation_ns / 1000U,
				result_mesh_ns / 1000U);
		last_commit_us = commit_us;
#endif
		if (error_code != FT_ERR_SUCCESS)
			return (error_code);
		/* Hand a newly published edit to the renderer before a terrain commit
		 * can delay its upload. Other ready remeshes may still publish. */
		if (first_edit_mesh != nullptr && first_edit_mesh->last_mesh_publication_voxel_revision
			== first_edit_mesh->voxel_revision)
			defer_terrain = true;
	#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
		const auto cleanup_start = std::chrono::steady_clock::now();
	#endif
		streamer.generation_pipeline_.retire_result(std::move(result));
	#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
		last_cleanup_us = static_cast<uint64_t>(std::chrono::duration_cast<
			std::chrono::microseconds>(std::chrono::steady_clock::now()
				- cleanup_start).count());
	#endif
		if (superseded_remesh)
			superseded_remeshes += 1;
		else
			processed += 1;
	}
	if (remesh_only)
		return (FT_ERR_SUCCESS);
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::WORLD_STREAM_DEFERRED_EDITS);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr,
			"Analytics: deferred-edit scope start failed (%d)\n",
			analytics_error);
#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
	const std::size_t deferred_before = streamer.deferred_edits_.size();
	const auto deferred_start = std::chrono::steady_clock::now();
#endif
	error_code = WorldDeferredEditApplier::apply(streamer, world, 16U,
		WORLD_STREAM_DEFERRED_EDIT_BUDGET_MS);
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr,
			"Analytics: deferred-edit scope end failed (%d)\n",
			analytics_error);
#if defined(DEBUG) && defined(LIBFT_ENABLE_ANALYTICS)
	const uint64_t deferred_us = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - deferred_start).count());
	if (sample_drain && deferred_us >= 8000U)
		std::fprintf(stderr,
			"[Analytics][World] slow deferred edits before=%zu after=%zu "
			"duration_us=" FT_UINT64_DECIMAL_FORMAT "\n", deferred_before,
			streamer.deferred_edits_.size(), deferred_us);
	const uint64_t drain_us = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count())
		- drain_start_us;
	if (drain_us >= 16000U)
		std::fprintf(stderr,
			"[Analytics][World] drain_parts total_us="
			FT_UINT64_DECIMAL_FORMAT " poll_us=" FT_UINT64_DECIMAL_FORMAT
			" commit_us=" FT_UINT64_DECIMAL_FORMAT " cleanup_us="
			FT_UINT64_DECIMAL_FORMAT " deferred_us="
			FT_UINT64_DECIMAL_FORMAT " processed=%d\n", drain_us,
			last_poll_us, last_commit_us, last_cleanup_us, deferred_us,
			processed);
#endif
#if defined(DEBUG)
	queued_after = sample_drain ? streamer.generation_pipeline_.queued_count() : 0U;
	completed_after = sample_drain ? streamer.generation_pipeline_.completed_count() : 0U;
	if (sample_drain
		&& (queued_before != 0U || completed_before != 0U
			|| queued_after != 0U || completed_after != 0U))
		std::fprintf(stderr,
			"[WorldGen] commit frame=" FT_UINT64_DECIMAL_FORMAT
			" queued=%zu->%zu completed=%zu->%zu processed=%d "
			"oldest_result_ns=" FT_UINT64_DECIMAL_FORMAT "\n",
			streamer.stream_frame_,
			queued_before, queued_after, completed_before, completed_after,
			processed,
			streamer.generation_pipeline_.oldest_completed_result_age_nanoseconds());
#endif
	return (error_code);
}
