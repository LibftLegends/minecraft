#include "../../src/world/WorldGenerationPipeline.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>

namespace
{
	bool light_input_can_change(uint8_t previous, uint8_t current,
		uint8_t receiver, int32_t cost) noexcept
	{
		const int32_t previous_input = std::max(0, previous - cost);
		const int32_t current_input = std::max(0, current - cost);
		if (current_input > previous_input)
			return (current_input > receiver);
		return (current_input < previous_input && current_input < receiver
			&& previous_input >= receiver);
	}
}

uint8_t WorldGenerationPipeline::BoundaryLightChange::effect_on(
	const WorldChunkReadState &receiver) const noexcept
{
	const uint32_t block = receiver.block_at(this->x, this->y, this->z);
	const uint8_t mesh_effect = block != GAME_VOXEL_AIR_BLOCK
		&& this->source_face_visible ? REMESH : 0U;
	const auto &metadata = voxel_get_block_metadata(block);
	if (metadata.occludes_faces != FT_FALSE || metadata.light_attenuation >= 15U)
		return (mesh_effect);
	if (receiver.light_valid == FT_FALSE || receiver.light == nullptr
		|| receiver.light->size() != WorldChunkReadState::LIGHT_SAMPLE_COUNT)
		return (static_cast<uint8_t>(mesh_effect | RELIGHT));
	const int32_t cost = std::max(1, static_cast<int32_t>(metadata.light_attenuation));
	const uint8_t packed = (*receiver.light)[
		WorldChunkReadState::light_offset(this->x, this->y, this->z)];
	if (light_input_can_change(voxel_light_sky(this->before),
			voxel_light_sky(this->after), voxel_light_sky(packed), cost)
		|| light_input_can_change(voxel_light_block(this->before),
			voxel_light_block(this->after), voxel_light_block(packed), cost))
		return (static_cast<uint8_t>(mesh_effect | RELIGHT));
	return (mesh_effect);
}

WorldGenerationPipeline::WorldGenerationPipeline() noexcept : requests_(),
retired_requests_(), results_(), retired_results_(), mutex_(), results_mutex_(), condition_(), pipeline_epoch_(1U),
	remesh_in_flight_(0U), active_requests_(0U),
	active_generation_requests_(0U), stopping_(false), active_request_ids_(),
	active_request_chunk_x_(), active_request_chunk_z_(),
	active_request_id_count_(0U), workers_(),
	maximum_queued_(0U), generation_worker_limit_(0U), initialized_(false)
{
}

WorldGenerationPipeline::Result::~Result() noexcept
{
	if (this->mesh != nullptr)
		(void)chunk_mesh_destroy(*this->mesh);
}

WorldGenerationPipeline::WorldGenerationPipeline(const WorldGenerationPipeline &other) noexcept
{
	(void)other;
}

WorldGenerationPipeline::~WorldGenerationPipeline() noexcept
{
	(void)this->destroy();
}

uint64_t WorldGenerationPipeline::oldest_completed_result_age_nanoseconds()
	const noexcept
{
	std::lock_guard<std::mutex> lock(this->results_mutex_);
	uint64_t oldest;
	uint64_t now;

	if (this->results_.empty())
		return (0U);
	oldest = 0U;
	for (const std::unique_ptr<Result> &result : this->results_)
	{
		if (result == nullptr || result->completed_at_nanoseconds == 0U)
			continue ;
		if (oldest == 0U || result->completed_at_nanoseconds < oldest)
			oldest = result->completed_at_nanoseconds;
	}
	if (oldest == 0U)
		return (0U);
	now = static_cast<uint64_t>(std::chrono::duration_cast<
		std::chrono::nanoseconds>(std::chrono::steady_clock::now()
		.time_since_epoch()).count());
	return (now >= oldest ? now - oldest : 0U);
}

WorldGenerationPipeline &WorldGenerationPipeline::operator=(const WorldGenerationPipeline &other) noexcept
{
	(void)other;
	return (*this);
}

std::size_t WorldGenerationPipeline::resolve_worker_count(std::size_t worker_count) noexcept
{
	unsigned int hardware_count;

	if (worker_count != 0U)
		return (worker_count);
	hardware_count = std::thread::hardware_concurrency();
	if (hardware_count <= 1U)
		worker_count = 1U;
	else if (hardware_count == 2U)
		worker_count = 1U;
	else
	{
		/* The world pipeline is not the only persistent worker system.  The
		 * remesh snapshot worker, the render thread, and (in analytics builds)
		 * the exporter also need scheduling capacity.  Leaving only one CPU
		 * for those users lets generation workers preempt the render loop on
		 * small machines and turns even stale-result commits into long wall
		 * clock pauses. */
		worker_count = static_cast<std::size_t>(hardware_count - 2U);
	}
	return (std::min<std::size_t>(worker_count, 4U));
}

int32_t WorldGenerationPipeline::initialize(std::size_t worker_count,
	std::size_t maximum_queued) noexcept
{
	std::size_t index;

	if (this->initialized_)
		return (FT_ERR_INVALID_OPERATION);
	worker_count = WorldGenerationPipeline::resolve_worker_count(worker_count);
	/* Keep two workers available for remesh/light requests while terrain
	 * generation is active.  A single reserved worker was insufficient on
	 * machines where generation saturated the CPU: the capture worker could
	 * produce an edit snapshot, but the edit then waited behind several heavy
	 * generation tasks. */
	this->generation_worker_limit_ = worker_count > 2U
		? worker_count - 2U : 1U;
	if (maximum_queued == 0U)
		maximum_queued = std::max<std::size_t>(worker_count * 4U,
			WorldGenerationPipeline::DEFAULT_MAXIMUM_QUEUED_REQUESTS);
	this->maximum_queued_ = maximum_queued;
	this->stopping_ = false;
	this->pipeline_epoch_.fetch_add(1U);
	this->interactive_remesh_epoch_.fetch_add(1U);
	try
	{
		index = 0U;
		while (index < worker_count)
		{
			this->workers_.emplace_back(&WorldGenerationWorkerLoop::run,
				std::ref(*this));
			index += 1U;
		}
	}
	catch (...)
	{
		this->stopping_ = true;
		this->condition_.notify_all();
		for (std::thread &worker : this->workers_)
			if (worker.joinable())
				worker.join();
		this->workers_.clear();
		return (FT_ERR_NO_MEMORY);
	}
	this->initialized_ = true;
	return (FT_ERR_SUCCESS);
}

int32_t WorldGenerationPipeline::destroy() noexcept
{
	{
		std::lock_guard<std::mutex> lock(this->mutex_);

		this->stopping_ = true;
		this->pipeline_epoch_.fetch_add(1U);
		this->interactive_remesh_epoch_.fetch_add(1U);
		this->requests_.clear();
	}
	this->condition_.notify_all();
	for (std::thread &worker : this->workers_)
		if (worker.joinable())
			worker.join();
	this->workers_.clear();
	this->remesh_in_flight_.store(0U);
	this->active_requests_.store(0U);
	this->active_generation_requests_.store(0U);
	{
		std::lock_guard<std::mutex> lock(this->mutex_);
		this->active_request_id_count_ = 0U;
		this->active_request_ids_.fill(0U);
		this->active_request_chunk_x_.fill(0);
		this->active_request_chunk_z_.fill(0);
	}
	this->generation_worker_limit_ = 0U;
	{
		std::lock_guard<std::mutex> lock(this->mutex_);

		this->requests_.clear();
		this->initialized_ = false;
	}
	{
		std::lock_guard<std::mutex> lock(this->results_mutex_);

		this->results_.clear();
	}
	{
		std::lock_guard<std::mutex> lock(this->mutex_);

		this->retired_requests_.clear();
		this->retired_results_.clear();
	}
	return (FT_ERR_SUCCESS);
}

int32_t WorldGenerationPipeline::submit_generation(uint64_t request_id,
	uint64_t world_epoch, uint64_t relevance_epoch,
	uint32_t generation_revision, int32_t chunk_x, int32_t chunk_z,
	const char *seed, const voxel_generation_config &config,
	uint32_t stage_mask, WorldGenerationOperation operation,
	const WorldChunkSnapshot *source_snapshot,
	const std::vector<GenerationFeaturePlan> *feature_plans,
	std::string terrain_chunk_path,
	const std::shared_ptr<const voxel_generation_config> &stream_config) noexcept
{
	std::unique_ptr<Request> request;
	int32_t error_code;
	const bool streaming = operation == WorldGenerationOperation::STREAM;

	if (streaming)
	{
		std::unique_lock<std::mutex> lock(this->mutex_, std::try_to_lock);
		if (!lock.owns_lock())
			return (FT_ERR_THREAD_BUSY);
		if (this->initialized_ && !this->stopping_
			&& this->requests_.size() >= this->maximum_queued_)
			return (FT_ERR_FULL);
	}
	error_code = WorldGenerationRequestBuilder::build(request, request_id,
			this->pipeline_epoch_.load(), world_epoch, relevance_epoch,
			generation_revision, chunk_x, chunk_z, seed, config, stage_mask,
			operation, source_snapshot, feature_plans, stream_config);
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	if (streaming)
		request->terrain_chunk_path = std::move(terrain_chunk_path);
	{
		std::unique_lock<std::mutex> lock(this->mutex_, std::defer_lock);
		if (!streaming)
			lock.lock();
		else if (!lock.try_lock())
			return (FT_ERR_THREAD_BUSY);

		if (!this->initialized_ || this->stopping_)
		{
		#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
			std::fprintf(stderr,
				"[WorldGen] submit generation rejected initialized=%d stopping=%d "
				"epoch=" FT_UINT64_DECIMAL_FORMAT " queued=%zu active=%zu\n",
				this->initialized_ ? 1 : 0, this->stopping_ ? 1 : 0,
				this->pipeline_epoch_.load(),
				this->requests_.size(), this->active_requests_.load());
		#endif
			return (FT_ERR_INVALID_STATE);
		}
		/* Remesh requests have their own bounded reservation through
		 * remesh_in_flight_.  Subtracting that reservation from the total queue
		 * here as well double-counts it: when the remesh side is empty, terrain
		 * generation is incorrectly capped below the actual queue capacity and
		 * absent stream candidates can remain CANDIDATE_ABSENT forever.  The
		 * worker loop separately enforces the generation concurrency quota, while
		 * this check only protects the shared queue's physical capacity. */
		if (this->requests_.size() >= this->maximum_queued_)
			return (FT_ERR_FULL);
		this->requests_.push_back(std::move(request));
	}
	this->condition_.notify_one();
	return (FT_ERR_SUCCESS);
}

int32_t WorldGenerationPipeline::submit_generation_batch(
	const std::vector<GenerationSubmission> &submissions) noexcept
{
	std::vector<std::unique_ptr<Request> > staged;
	std::size_t index;
	std::size_t published;
	uint64_t cancellation_epoch;
	int32_t error_code;

	if (submissions.empty())
		return (FT_ERR_SUCCESS);
	cancellation_epoch = this->pipeline_epoch_.load();
	try
	{
		staged.reserve(submissions.size());
	}
	catch (...)
	{
		return (FT_ERR_NO_MEMORY);
	}
	index = 0U;
	while (index < submissions.size())
	{
		const GenerationSubmission &submission = submissions[index];
		std::unique_ptr<Request> request;

		if (submission.config == nullptr)
			return (FT_ERR_INVALID_ARGUMENT);
		error_code = WorldGenerationRequestBuilder::build(request,
			submission.request_id, cancellation_epoch,
			submission.world_epoch, submission.relevance_epoch,
			submission.generation_revision, submission.chunk_x,
			submission.chunk_z, submission.seed, *submission.config,
			submission.stage_mask, submission.operation,
			submission.source_snapshot, submission.feature_plans);
		if (error_code != FT_ERR_SUCCESS)
			return (error_code);
		try
		{
			staged.push_back(std::move(request));
		}
		catch (...)
		{
			return (FT_ERR_NO_MEMORY);
		}
		++index;
	}
	{
		std::lock_guard<std::mutex> lock(this->mutex_);

		if (!this->initialized_ || this->stopping_
			|| this->pipeline_epoch_.load() != cancellation_epoch)
			return (FT_ERR_INVALID_STATE);
		if (submissions.size() > this->maximum_queued_
			|| this->requests_.size() > this->maximum_queued_
				- submissions.size())
			return (FT_ERR_FULL);
		published = 0U;
		try
		{
			while (published < staged.size())
			{
				this->requests_.push_back(std::move(staged[published]));
				++published;
			}
		}
		catch (...)
		{
			while (published > 0U)
			{
				this->requests_.pop_back();
				--published;
			}
			return (FT_ERR_NO_MEMORY);
		}
	}
	this->condition_.notify_all();
	return (FT_ERR_SUCCESS);
}

int32_t WorldGenerationPipeline::submit_remesh(uint64_t request_id,
	uint64_t world_epoch, uint64_t relevance_epoch,
	uint32_t generation_revision, int32_t chunk_x, int32_t chunk_z,
	uint64_t voxel_revision, uint64_t light_revision,
	uint16_t content_version, uint16_t light_input_version,
	WorldChunkSnapshot &&snapshot,
	const voxel_light_update_config *light_update_config,
	ft_bool interactive, ft_bool geometry_only,
	ft_bool incremental_additive_light,
	ft_bool incremental_removal_light,
	int32_t incremental_local_x, int32_t incremental_local_y,
	int32_t incremental_local_z,
	uint32_t incremental_old_block_id, uint32_t incremental_new_block_id,
	const std::vector<WorldGenerationPipeline::IncrementalLightSeed>
		*incremental_light_seeds,
	const std::shared_ptr<std::atomic<uint64_t>> &cancellation_token,
	uint64_t cancellation_token_value) noexcept
{
	std::unique_ptr<Request> request;
	int32_t error_code;
	voxel_light_update_config resolved_light_config;

	voxel_light_update_config_defaults(resolved_light_config);
	if (light_update_config != nullptr)
		resolved_light_config = *light_update_config;
	error_code = WorldGenerationRequestBuilder::build_remesh(request,
			request_id, this->request_epoch(interactive), world_epoch,
			relevance_epoch, generation_revision, chunk_x, chunk_z,
			voxel_revision, light_revision, content_version, light_input_version,
			std::move(snapshot),
			resolved_light_config, interactive, geometry_only,
			incremental_additive_light,
			incremental_removal_light, incremental_local_x,
			incremental_local_y, incremental_local_z, incremental_old_block_id,
			incremental_new_block_id, incremental_light_seeds,
			cancellation_token, cancellation_token_value);
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	{
		std::lock_guard<std::mutex> lock(this->mutex_);

		if (!this->initialized_ || this->stopping_)
		{
		#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
			std::fprintf(stderr,
				"[WorldGen] submit remesh rejected initialized=%d stopping=%d "
				"epoch=" FT_UINT64_DECIMAL_FORMAT " queued=%zu active=%zu\n",
				this->initialized_ ? 1 : 0, this->stopping_ ? 1 : 0,
				this->pipeline_epoch_.load(),
				this->requests_.size(), this->active_requests_.load());
		#endif
			return (FT_ERR_INVALID_STATE);
		}
		/* The capture can be superseded while the request is being built.
		 * Reject it before it can replace the newer request or take a slot. */
		if (request->cancellation_epoch != this->request_epoch(request->remesh_interactive)
			|| (request->cancellation_token != nullptr
				&& request->cancellation_token->load(std::memory_order_acquire)
					!= request->cancellation_token_value))
			return (FT_ERR_INVALID_STATE);
		auto iterator = this->requests_.begin();
		while (iterator != this->requests_.end())
		{
			if (*iterator != nullptr
				&& (*iterator)->operation == WorldGenerationOperation::REMESH
				&& (*iterator)->chunk_x == chunk_x
				&& (*iterator)->chunk_z == chunk_z)
			{
				const auto superseded = iterator++;
				this->retired_requests_.splice(this->retired_requests_.end(), this->requests_, superseded);
				this->release_remesh_slot();
				this->condition_.notify_one();
			}
			else
				++iterator;
		}
		/* Only a standalone geometry preview may use the extra slot. Its
		 * lighting retry must compete for the ordinary slots again. */
		const std::size_t remesh_limit =
			request->snapshot->geometry_preview_only ? 3U : 2U;
		if (this->remesh_in_flight_.load() >= remesh_limit)
			return (FT_ERR_FULL);
		/* remesh_in_flight_ already bounds replacement work independently from
		 * terrain-generation queue occupancy.  Do not reserve queue entries by
		 * subtracting a second quota here: that can strand generation requests
		 * even when no remesh request is waiting for service. */
		if (this->requests_.size() >= this->maximum_queued_)
			return (FT_ERR_FULL);
		this->remesh_in_flight_.fetch_add(1U);
		this->requests_.push_front(std::move(request));
	}
	this->condition_.notify_one();
	return (FT_ERR_SUCCESS);
}

int32_t WorldGenerationPipeline::poll(std::unique_ptr<Result> &result,
	bool remesh_only, bool wait_for_results) noexcept
{
	result.reset();
	std::unique_lock<std::mutex> lock(this->results_mutex_, std::defer_lock);
	if (wait_for_results)
		lock.lock();
	else if (!lock.try_lock())
		return (FT_ERR_THREAD_BUSY);

	/* A generation result can be large and numerous during startup.  Always
	 * commit an interactive remesh first, then another remesh, so a ready edit
	 * is not hidden behind background publication or the FIFO generation
	 * backlog.  Worker selection already provides a generation escape; this
	 * only affects publication order. */
	auto iterator = this->results_.end();
	for (std::deque<std::unique_ptr<Result>>::iterator candidate =
		this->results_.begin(); candidate != this->results_.end(); ++candidate)
	{
		if (*candidate != nullptr
			&& (*candidate)->operation == WorldGenerationOperation::REMESH)
		{
			if ((*candidate)->interactive_remesh != FT_FALSE)
			{
				iterator = candidate;
				break ;
			}
			if (iterator == this->results_.end())
				iterator = candidate;
		}
	}
	if (iterator == this->results_.end() && !remesh_only)
		iterator = this->results_.begin();
	if (iterator == this->results_.end())
		return (FT_ERR_NOT_FOUND);
	result = std::move(*iterator);
	this->results_.erase(iterator);
	return (FT_ERR_SUCCESS);
}

void WorldGenerationPipeline::retire_result(
	std::unique_ptr<Result> result) noexcept
{
	if (result == nullptr)
		return ;
	{
		std::lock_guard<std::mutex> lock(this->mutex_);
		this->retired_results_.push_back(std::move(result));
	}
	this->condition_.notify_one();
}

int32_t WorldGenerationPipeline::retire_chunk(
	std::unique_ptr<WorldChunk> chunk) noexcept
{
	std::unique_ptr<Result> result(new (std::nothrow) Result());

	if (result == nullptr || chunk == nullptr)
		return (result == nullptr ? FT_ERR_NO_MEMORY : FT_ERR_INVALID_ARGUMENT);
	chunk->cancel_remesh_work();
	result->chunk = std::move(chunk);
	this->retire_result(std::move(result));
	return (FT_ERR_SUCCESS);
}

int32_t WorldGenerationPipeline::capture_snapshot(const WorldChunk &target,
	const WorldChunk *west, const WorldChunk *east, const WorldChunk *north,
	const WorldChunk *south, const WorldChunk *northwest,
	const WorldChunk *northeast, const WorldChunk *southwest,
	const WorldChunk *southeast, WorldChunkSnapshot &snapshot) const noexcept
{
	return (WorldChunkSnapshotCapture::capture(target, west, east, north, south,
		northwest, northeast, southwest, southeast, snapshot));
}

uint64_t WorldGenerationPipeline::request_epoch(ft_bool interactive_remesh) const noexcept
{
	return (interactive_remesh != FT_FALSE ? this->interactive_remesh_epoch_.load()
		: this->pipeline_epoch_.load());
}

void WorldGenerationPipeline::cancel_queued(bool keep_interactive_remeshes) noexcept
{
	{
		std::lock_guard<std::mutex> lock(this->mutex_);
		this->pipeline_epoch_.fetch_add(1U);
		if (!keep_interactive_remeshes)
			this->interactive_remesh_epoch_.fetch_add(1U);
		if (this->requests_.empty())
			return ;
		for (auto iterator = this->requests_.begin(); iterator != this->requests_.end();)
		{
			const auto queued = iterator++;
			const std::unique_ptr<Request> &request = *queued;
			if (request != nullptr && request->operation == WorldGenerationOperation::REMESH)
			{
				if (keep_interactive_remeshes && request->remesh_interactive != FT_FALSE
					&& (request->cancellation_token == nullptr
						|| request->cancellation_token->load(std::memory_order_acquire)
							== request->cancellation_token_value))
					continue ;
				this->release_remesh_slot();
			}
			/* Free detached payloads on a worker after it releases the lock. */
			this->retired_requests_.splice(this->retired_requests_.end(), this->requests_, queued);
		}
	}
	this->condition_.notify_all();
}

std::size_t WorldGenerationPipeline::queued_count() const noexcept
{
	std::lock_guard<std::mutex> lock(this->mutex_);

	return (this->requests_.size());
}

std::size_t WorldGenerationPipeline::completed_count() const noexcept
{
	std::lock_guard<std::mutex> lock(this->results_mutex_);

	return (this->results_.size());
}

std::size_t WorldGenerationPipeline::active_count() const noexcept
{
	return (this->active_requests_.load());
}

std::size_t WorldGenerationPipeline::active_generation_count() const noexcept
{
	return (this->active_generation_requests_.load());
}

std::size_t WorldGenerationPipeline::remesh_in_flight_count() const noexcept
{
	return (this->remesh_in_flight_.load());
}

bool WorldGenerationPipeline::has_request_or_result(uint64_t request_id,
	bool wait_for_queues) const noexcept
{
	{
		std::unique_lock<std::mutex> lock(this->mutex_, std::defer_lock);
		if (wait_for_queues)
			lock.lock();
		else if (!lock.try_lock())
			return (true);
		for (std::size_t index = 0U; index < this->active_request_id_count_; ++index)
			if (this->active_request_ids_[index] == request_id)
				return (true);
		for (const std::unique_ptr<Request> &request : this->requests_)
		{
			if (request != nullptr && request->request_id == request_id)
				return (true);
		}
	}
	{
		std::unique_lock<std::mutex> lock(this->results_mutex_, std::defer_lock);
		if (wait_for_queues)
			lock.lock();
		else if (!lock.try_lock())
			return (true);
		for (const std::unique_ptr<Result> &result : this->results_)
		{
			if (result != nullptr && result->request_id == request_id)
				return (true);
		}
	}
	return (false);
}

bool WorldGenerationPipeline::has_remesh_for_chunk(int32_t chunk_x,
	int32_t chunk_z) const noexcept
{
	{
		std::unique_lock<std::mutex> lock(this->mutex_, std::try_to_lock);
		if (!lock.owns_lock())
			return (true);
		for (std::size_t index = 0U; index < this->active_request_id_count_; ++index)
			if (this->active_request_chunk_x_[index] == chunk_x
				&& this->active_request_chunk_z_[index] == chunk_z)
				return (true);
		for (const std::unique_ptr<Request> &request : this->requests_)
			if (request != nullptr
				&& request->operation == WorldGenerationOperation::REMESH
				&& request->chunk_x == chunk_x && request->chunk_z == chunk_z)
				return (true);
	}
	{
		std::unique_lock<std::mutex> lock(this->results_mutex_, std::try_to_lock);
		if (!lock.owns_lock())
			return (true);
		for (const std::unique_ptr<Result> &result : this->results_)
			if (result != nullptr
				&& result->operation == WorldGenerationOperation::REMESH
				&& result->chunk_x == chunk_x && result->chunk_z == chunk_z)
				return (true);
	}
	return (false);
}

void WorldGenerationPipeline::release_remesh_slot() noexcept
{
	std::size_t observed_count;

	observed_count = this->remesh_in_flight_.load();
	while (observed_count != 0U
		&& !this->remesh_in_flight_.compare_exchange_weak(observed_count,
			observed_count - 1U))
		continue ;
}

bool WorldGenerationPipeline::is_initialized() const noexcept
{
	return (this->initialized_);
}
