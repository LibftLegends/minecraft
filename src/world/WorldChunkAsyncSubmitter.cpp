#include "../../src/world/WorldChunkAsyncSubmitter.hpp"
#include "../../src/diagnostics/RuntimeAnalytics.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iterator>

namespace
{
	static bool playable_ring_is_ready(
		const WorldChunkStreamer &streamer) noexcept
	{
		const int32_t radius = WorldCoordinates::render_distance_to_chunk_radius(
			WorldCoordinates::MIN_RENDER_DISTANCE);
		const int32_t radius_squared = radius * radius;

		for (const WorldChunkStreamer::StreamCandidate &candidate
			: streamer.stream_candidates_)
		{
			if (candidate.dist_sq > radius_squared)
				break ;
			if (candidate.state != WorldChunkStreamer::CANDIDATE_READY)
				return (false);
		}
		return (true);
	}

	static bool remesh_candidate_is_better(const WorldChunk &candidate,
		const WorldChunk *best, int32_t center_chunk_x,
		int32_t center_chunk_z) noexcept
	{
		int64_t candidate_dx;
		int64_t candidate_dz;
		int64_t best_dx;
		int64_t best_dz;
		int64_t candidate_distance;
		int64_t best_distance;

		if (best == nullptr)
			return (true);
		candidate_dx = static_cast<int64_t>(candidate.chunk_x)
			- static_cast<int64_t>(center_chunk_x);
		candidate_dz = static_cast<int64_t>(candidate.chunk_z)
			- static_cast<int64_t>(center_chunk_z);
		best_dx = static_cast<int64_t>(best->chunk_x)
			- static_cast<int64_t>(center_chunk_x);
		best_dz = static_cast<int64_t>(best->chunk_z)
			- static_cast<int64_t>(center_chunk_z);
		candidate_distance = candidate_dx * candidate_dx
			+ candidate_dz * candidate_dz;
		best_distance = best_dx * best_dx + best_dz * best_dz;
		if (candidate_distance != best_distance)
			return (candidate_distance < best_distance);
		return (candidate.chunk_x < best->chunk_x
			|| (candidate.chunk_x == best->chunk_x
				&& candidate.chunk_z < best->chunk_z));
	}

	static bool has_prioritized_remesh(
		const WorldChunkStreamer &streamer, int32_t chunk_x,
		int32_t chunk_z) noexcept
	{
		for (const WorldChunkStreamer::RemeshPriority &priority
			: streamer.priority_remeshes_)
		{
			if (priority.chunk_x == chunk_x && priority.chunk_z == chunk_z)
				return (true);
		}
		return (false);
	}
}

WorldChunkAsyncSubmitter::WorldChunkAsyncSubmitter()
{
}

WorldChunkAsyncSubmitter::WorldChunkAsyncSubmitter(const WorldChunkAsyncSubmitter &other)
{
	(void)other;
}

WorldChunkAsyncSubmitter::~WorldChunkAsyncSubmitter()
{
}

WorldChunkAsyncSubmitter &WorldChunkAsyncSubmitter::operator=(const WorldChunkAsyncSubmitter &other)
{
	(void)other;
	return (*this);
}

bool WorldChunkAsyncSubmitter::submit_async_candidate(WorldChunkStreamer &streamer,
	WorldChunkStreamer::StreamCandidate &candidate, int32_t chunk_x,
	int32_t chunk_z, int32_t *submitted, int32_t budget) noexcept
{
	uint64_t request_id;
	int32_t error_code;
	std::vector<WorldGenerationPipeline::GenerationFeaturePlan>
		completed_feature_plans;
	std::string terrain_chunk_path;

	request_id = streamer.next_request_id_++;
	error_code = streamer.world_.terrain_chunk_store().capture_stream_path(
		chunk_x, chunk_z, terrain_chunk_path, false);
	if (error_code == FT_ERR_THREAD_BUSY)
		return (true);
	if (error_code == FT_ERR_SUCCESS)
		error_code = streamer.world_.revision_manager.copy_completed_chunk_feature_plans(
			chunk_x, chunk_z, completed_feature_plans);
	if (error_code == FT_ERR_SUCCESS && streamer.stream_generation_config_ == nullptr)
	{
		try
		{
			auto config = std::make_shared<voxel_generation_config>();
			error_code = config->initialize(streamer.world_.voxel_context.config());
			if (error_code == FT_ERR_SUCCESS)
				streamer.stream_generation_config_ = std::move(config);
		}
		catch (...)
		{
			error_code = FT_ERR_NO_MEMORY;
		}
	}
	if (error_code != FT_ERR_SUCCESS)
	{
		candidate.state = WorldChunkStreamer::CANDIDATE_FAILED_RETRYABLE;
		candidate.last_error = error_code;
		candidate.retry_frames = 1;
		return (false);
	}
	error_code = streamer.generation_pipeline_.submit_generation(request_id,
			streamer.world_epoch_, streamer.stream_relevance_epoch_,
			streamer.generation_revision_, chunk_x, chunk_z,
			streamer.world_.seed, *streamer.stream_generation_config_,
			VOXEL_STAGE_BASE_TERRAIN | VOXEL_STAGE_CAVES | VOXEL_STAGE_FLUIDS | VOXEL_STAGE_DECORATION | VOXEL_STAGE_STRUCTURES | VOXEL_STAGE_ORES,
			WorldGenerationPipeline::WorldGenerationOperation::STREAM,
		nullptr, completed_feature_plans.empty()
			? nullptr : &completed_feature_plans, std::move(terrain_chunk_path),
		streamer.stream_generation_config_);
	if (error_code == FT_ERR_FULL || error_code == FT_ERR_THREAD_BUSY)
		return (true);
	if (error_code != FT_ERR_SUCCESS)
	{
		candidate.state = WorldChunkStreamer::CANDIDATE_FAILED_RETRYABLE;
		candidate.last_error = error_code;
		candidate.retry_frames = 1;
		return (false);
	}
	candidate.state = WorldChunkStreamer::CANDIDATE_GENERATING;
	candidate.queued_frame = streamer.stream_frame_;
	candidate.request_id = request_id;
	*submitted += 1;
	if (budget > 0 && *submitted >= budget)
		return (true);
	return (false);
}

bool WorldChunkAsyncSubmitter::process_async_candidate(WorldChunkStreamer &streamer,
	WorldChunkStreamer::StreamCandidate &candidate, int32_t *submitted,
	int32_t budget) noexcept
{
	int32_t chunk_x;
	int32_t chunk_z;

	if (candidate.state == WorldChunkStreamer::CANDIDATE_READY
		|| candidate.state == WorldChunkStreamer::CANDIDATE_GENERATING
		|| candidate.state == WorldChunkStreamer::CANDIDATE_MESHING
		|| candidate.state == WorldChunkStreamer::CANDIDATE_QUEUED)
		return (false);
	if (candidate.retry_frames > 0)
	{
		candidate.retry_frames -= 1;
		return (false);
	}
	WorldChunkCandidateScanner::refresh_stale_candidate(streamer, candidate);
	chunk_x = streamer.world_.center_chunk_x + candidate.offset_x;
	chunk_z = streamer.world_.center_chunk_z + candidate.offset_z;
	if (streamer.world_.find_chunk(chunk_x, chunk_z) != nullptr)
	{
		candidate.state = WorldChunkStreamer::CANDIDATE_READY;
		return (false);
	}
	return (WorldChunkAsyncSubmitter::submit_async_candidate(streamer,
			candidate, chunk_x, chunk_z, submitted, budget));
}

int32_t WorldChunkAsyncSubmitter::submit_dirty_remeshes(
	WorldChunkStreamer &streamer, std::chrono::steady_clock::time_point deadline) noexcept
{
	int32_t dirty_index;
	int32_t scanned_count;
	int32_t error_code;
	/* Dirty chunks are coalesced by mesh_dirty. Keep the discovery scan small
	 * so a large loaded world cannot consume a frame while looking for work;
	 * the cursor preserves eventual progress across frames. */
	int32_t scan_budget;
	int32_t queue_budget;
	int32_t best_dirty_index;
	WorldChunk *best_dirty_chunk;
	int32_t priority_center_x;
	int32_t priority_center_z;
	bool playable_ring_ready;
	bool local_only;
	const voxel_light_update_config &light_config =
		streamer.light_update_config_;
	scan_budget = static_cast<int32_t>(light_config.target_nodes_per_frame);
	if (scan_budget < static_cast<int32_t>(light_config.min_nodes_per_frame))
		scan_budget = static_cast<int32_t>(light_config.min_nodes_per_frame);
	if (scan_budget > static_cast<int32_t>(light_config.max_nodes_per_frame))
		scan_budget = static_cast<int32_t>(light_config.max_nodes_per_frame);
	constexpr int32_t max_remesh_checks = 64;
	scan_budget = std::min(scan_budget, max_remesh_checks);
	queue_budget = static_cast<int32_t>(light_config.max_nodes_per_frame);
	if (queue_budget > 1)
		queue_budget = 1;

	if (streamer.world_.chunk_count <= 0)
		return (FT_ERR_SUCCESS);
	/* During startup/recenter, generation still owns most of the queue, but
	 * loaded chunks in the camera's local 3x3 neighborhood must not wait for
	 * the entire playable ring before their border lighting can converge. Keep
	 * distant arrival remeshes gated until the ring is ready; local dirty work
	 * is small, bounded, and remains subject to the worker's generation escape.
	 */
	playable_ring_ready = playable_ring_is_ready(streamer);
	local_only = !playable_ring_ready;
	/* Keep the startup throttle, but don't leave the worker idle for an
	 * extra frame between adjacent light updates once the ring is ready. */
	if (streamer.stream_frame_ < streamer.next_remesh_submission_frame_
		&& (!playable_ring_ready
			|| streamer.generation_pipeline_.remesh_in_flight_count() != 0U
			|| streamer.stream_frame_ + 1U < streamer.next_remesh_submission_frame_))
		return (FT_ERR_SUCCESS);
	/* A background arrival must eventually receive service even when visible
	 * edits keep producing interactive invalidations.  The worker's existing
	 * generation escape still bounds this promotion's priority. */
	streamer.promote_starved_remeshes();
	if (streamer.remesh_priority_anchor_valid_
		&& streamer.stream_frame_
			>= streamer.remesh_priority_anchor_expiry_frame_)
		streamer.remesh_priority_anchor_valid_ = false;
	/* Keep the visible neighborhood ahead of distant arrival work, but retain
	 * one bounded interactive solve at a time. The priority queue deduplicates
	 * repeated notifications and the normal scan still services everything
	 * outside this local window. */
	{
		static const int32_t offsets[9][2] = {{-1, -1}, {0, -1}, {1, -1},
			{-1, 0}, {0, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}};
		int32_t offset_index = 0;
		while (offset_index < 9)
		{
			WorldChunk *nearby_chunk = streamer.world_.find_chunk_mutable(
				streamer.world_.center_chunk_x + offsets[offset_index][0],
				streamer.world_.center_chunk_z + offsets[offset_index][1]);
			if (nearby_chunk != nullptr && nearby_chunk->initialized
				&& nearby_chunk->mesh_dirty
				&& nearby_chunk->pending_mesh_request_id == 0U)
				streamer.enqueue_background_remesh(nearby_chunk->chunk_x,
					nearby_chunk->chunk_z);
			offset_index += 1;
		}
	}
	if (streamer.priority_remesh_pending_)
	{
		int32_t inspected = 0;
		/* A lighting dependency can block the first entry. Try another ready
		 * chunk within this frame's scan budget before waiting another frame. */
		for (int32_t attempt = 0; attempt < 3 && inspected < scan_budget; ++attempt)
		{
			WorldChunk *ready = nullptr;
			for (auto entry = streamer.priority_remeshes_.begin();
				entry != streamer.priority_remeshes_.end() && inspected < scan_budget
					&& (inspected == 0 || std::chrono::steady_clock::now() < deadline);)
			{
				WorldChunk *chunk = streamer.world_.find_chunk_mutable(
					entry->chunk_x, entry->chunk_z);
				inspected += 1;
				if (chunk == nullptr || !chunk->mesh_dirty)
					entry = streamer.priority_remeshes_.erase(entry);
				else if (chunk->pending_mesh_request_id != 0U)
					++entry;
				else
				{
					ready = chunk;
					break ;
				}
			}
			if (ready == nullptr)
				break ;
			/* Keep the seeds until the matching result publishes its light. */
			error_code = streamer.queue_chunk_remesh(*ready);
			if (error_code == FT_ERR_SUCCESS && ready->pending_mesh_request_id != 0U)
			{
				streamer.next_remesh_submission_frame_ = streamer.stream_frame_ + 2U;
				return (FT_ERR_SUCCESS);
			}
			if (error_code != FT_ERR_SUCCESS && error_code != FT_ERR_FULL)
				return (error_code);
			if (error_code != FT_ERR_FULL)
				break ;
			const auto blocked = std::find_if(streamer.priority_remeshes_.begin(),
				streamer.priority_remeshes_.end(), [ready](const auto &entry)
			{
				return (entry.chunk_x == ready->chunk_x && entry.chunk_z == ready->chunk_z);
			});
			if (blocked == streamer.priority_remeshes_.end()
				|| std::next(blocked) == streamer.priority_remeshes_.end())
				break ;
			std::rotate(blocked, std::next(blocked), streamer.priority_remeshes_.end());
		}
		streamer.priority_remesh_pending_ = !streamer.priority_remeshes_.empty();
		if (streamer.priority_remesh_pending_)
		{
			streamer.priority_remesh_chunk_x_ =
				streamer.priority_remeshes_.front().chunk_x;
			streamer.priority_remesh_chunk_z_ =
				streamer.priority_remeshes_.front().chunk_z;
		}
	}
	dirty_index = streamer.dirty_remesh_cursor_;
	scanned_count = 0;
	best_dirty_index = -1;
	best_dirty_chunk = nullptr;
	priority_center_x = streamer.world_.center_chunk_x;
	priority_center_z = streamer.world_.center_chunk_z;
	if (streamer.remesh_priority_anchor_valid_)
	{
		priority_center_x = streamer.remesh_priority_anchor_x_;
		priority_center_z = streamer.remesh_priority_anchor_z_;
	}
	while (scanned_count < scan_budget
		&& scanned_count < streamer.world_.chunk_count
		&& (scanned_count == 0 || std::chrono::steady_clock::now() < deadline))
	{
		const WorldChunk &candidate = streamer.world_.chunks[dirty_index];
		const int32_t candidate_dx = candidate.chunk_x
			- streamer.world_.center_chunk_x;
		const int32_t candidate_dz = candidate.chunk_z
			- streamer.world_.center_chunk_z;
		const bool candidate_is_local = candidate_dx >= -1
			&& candidate_dx <= 1 && candidate_dz >= -1 && candidate_dz <= 1;
		if ((!local_only || candidate_is_local)
			&& candidate.initialized
			&& streamer.world_.chunks[dirty_index].mesh_dirty
			&& streamer.world_.chunks[dirty_index].pending_mesh_request_id == 0U
			/* A prioritized edit carries immutable seed metadata.  Letting the
			 * generic dirty scan submit the same chunk would erase that metadata
			 * and turn an incremental edit into an unrelated full relight. */
			&& !has_prioritized_remesh(streamer,
				streamer.world_.chunks[dirty_index].chunk_x,
				streamer.world_.chunks[dirty_index].chunk_z)
			&& remesh_candidate_is_better(streamer.world_.chunks[dirty_index],
				best_dirty_chunk, priority_center_x, priority_center_z))
		{
			best_dirty_chunk = &streamer.world_.chunks[dirty_index];
			best_dirty_index = dirty_index;
		}
		dirty_index = (dirty_index + 1) % streamer.world_.chunk_count;
		scanned_count += 1;
	}
	streamer.dirty_remesh_cursor_ = dirty_index;
	if (best_dirty_index >= 0
		&& streamer.generation_pipeline_.remesh_in_flight_count()
			< static_cast<std::size_t>(queue_budget))
	{
		error_code = streamer.queue_chunk_remesh(
			*best_dirty_chunk);
		if (error_code != FT_ERR_SUCCESS && error_code != FT_ERR_FULL)
			return (error_code);
		if (error_code == FT_ERR_SUCCESS
			&& best_dirty_chunk->pending_mesh_request_id != 0U)
			streamer.next_remesh_submission_frame_ = streamer.stream_frame_ + 2U;
	}
	return (FT_ERR_SUCCESS);
}

int32_t WorldChunkAsyncSubmitter::stream_chunks_async(WorldChunkStreamer &streamer,
	int32_t stream_radius, int32_t budget, int32_t *generated) noexcept
{
	int32_t error_code;
	int32_t submitted;
	int32_t scanned;
	int32_t candidate_count;
	constexpr int32_t max_candidate_checks = 64;
	const auto deadline = std::chrono::steady_clock::now()
		+ std::chrono::microseconds(1000);

	(void)generated;
	(void)stream_radius;
	/* Dirty edit/remesh work has priority over streaming new chunks.  This
	 * submits the edited geometry and its bounded lighting work before the
	 * candidate scanner can consume the frame's worker capacity. */
	{
		RuntimeAnalyticsTimer timing(RuntimeAnalyticsScope::WORLD_STREAM_REMESH_DISPATCH);
		error_code = WorldChunkAsyncSubmitter::submit_dirty_remeshes(streamer, deadline);
	}
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	/* Do not stop world streaming merely because an interactive remesh is
	 * present.  Interactive work is already selected ahead of generation by
	 * WorldGenerationWorkerLoop, and the pipeline reserves generation capacity.
	 * Returning here globally stranded every still-absent candidate whenever a
	 * background remesh was promoted, leaving the world with no active or
	 * pending generation work. */
	RuntimeAnalyticsTimer timing(RuntimeAnalyticsScope::WORLD_STREAM_CANDIDATES);
	/* A zero generation credit leaves this frame to edits. Candidate retry
	 * delays are counted in visits, so the cursor must resume where it stops. */
	if (budget <= 0)
		return (FT_ERR_SUCCESS);
	submitted = 0;
	scanned = 0;
	candidate_count = static_cast<int32_t>(streamer.stream_candidates_.size());
	while (scanned < std::min(candidate_count, max_candidate_checks)
		&& (scanned == 0 || std::chrono::steady_clock::now() < deadline))
	{
		WorldChunkStreamer::StreamCandidate &candidate = streamer.stream_candidates_[streamer.stream_candidate_cursor_];
		const int32_t submitted_before = submitted;
		const bool stop = WorldChunkAsyncSubmitter::process_async_candidate(
			streamer, candidate, &submitted, budget);

		/* A busy or full queue leaves this candidate at the front for the
		 * next frame. Skipping it here can strand the nearest missing chunk
		 * behind a full sweep of low-priority terrain. */
		if (stop && submitted == submitted_before)
			break ;
		streamer.stream_candidate_cursor_ = (streamer.stream_candidate_cursor_
				+ 1U) % streamer.stream_candidates_.size();
		scanned += 1;
		if (stop)
			break ;
	}
	return (FT_ERR_SUCCESS);
}
