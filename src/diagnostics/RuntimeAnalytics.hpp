#ifndef RUNTIME_ANALYTICS_HPP
# define RUNTIME_ANALYTICS_HPP

# include <cstdint>
# include "../../Libft/Modules/Errno/errno.hpp"

enum class RuntimeAnalyticsScope : uint32_t
{
    INPUT_PHASE = 0U,
    WORLD_UPDATE_PHASE = 1U,
    RENDER_PHASE = 2U,
    FRAME_PRESENT_PHASE = 3U,
    APPLICATION_RENDER = 4U,
    GAME_SESSION_RENDER = 5U,
    VOXEL_RENDER_WORLD = 6U,
    VOXEL_RENDER_GPU = 7U,
    VOXEL_RENDER_SOFTWARE = 8U,
    GAME_UPDATE = 9U,
    PLAYER_MOTION = 10U,
    WORLD_STREAM_UPDATE = 11U,
    BLOCK_INTERACTION = 12U,
    GPU_CLEAR_SKY = 13U,
    GPU_BATCH_COLLECT = 14U,
    GPU_SOLID_FLUSH = 15U,
    GPU_WATER_FLUSH = 16U,
    GPU_OVERLAY = 17U,
    SOFTWARE_PREPARE = 18U,
    SOFTWARE_MESHES = 19U,
    SOFTWARE_POSTPROCESS = 20U,
    WORLD_STREAM_DRAIN = 21U,
    WORLD_STREAM_DISPATCH = 22U,
    GPU_DRAW_CROSSHAIR = 23U,
    GPU_MESH_UPLOAD = 24U,
    WORLD_STREAM_COMMIT = 25U,
    WORLD_STREAM_DEFERRED_EDITS = 26U,
    GPU_BATCH_SIGNATURE = 27U,
    GPU_BATCH_CACHE_SYNC = 28U,
    GPU_BATCH_VISIBILITY_SCAN = 29U,
    WORLD_STREAM_RECENTER = 30U,
    INPUT_DEVICE_POLL = 31U,
    MINING_CHECKPOINT = 32U,
    WORLD_STREAM_SAVE = 33U,
    CHUNK_READ_STATE_PUBLISH = 34U,
    SESSION_SNAPSHOT_CAPTURE = 35U,
    SESSION_SNAPSHOT_IDENTITY_CHECK = 36U,
    SESSION_SNAPSHOT_ENCODE = 37U,
    GROUND_ITEM_PICKUP = 38U,
    SESSION_ENCODE_VALIDATION = 39U,
    SESSION_ENCODE_CHARACTER = 40U,
    SESSION_ENCODE_GROUND_ITEMS = 41U,
    SESSION_ENCODE_RECIPE_JOURNAL = 42U,
    GPU_ITEM_MARKERS = 43U,
    GPU_OVERLAY_TRANSFER = 44U,
    GPU_OVERLAY_DRAW = 45U,
    WORLD_STREAM_LOCK_WAIT = 46U,
    WORLD_STREAM_REMESH_DISPATCH = 47U,
    WORLD_STREAM_CANDIDATES = 48U,
    ITEM_MARKER_QUERY = 49U,
    ITEM_MARKER_RAYCAST = 50U,
    GAMEPLAY_CHECKPOINT = 51U,
    WORLD_SIMULATION = 52U,
    SIMULATION_CROPS = 53U,
    SIMULATION_ANIMALS = 54U,
    SIMULATION_PROJECTILES = 55U,
    SIMULATION_SPAWNERS = 56U,
    SIMULATION_FURNACES = 57U,
    SESSION_SAVE = 58U,
    WORLD_REMESH_CAPTURE_FAILURES = 59U,
    WORLD_REMESH_ORPHAN_SCAN = 60U,
    WORLD_STREAM_PLAN = 61U,
    COUNT = 62U
};

class RuntimeAnalytics
{
  public:
#if defined(LIBFT_ENABLE_ANALYTICS)
    static int32_t initialize(ft_bool start_exporter = FT_TRUE,
        ft_bool enable_recording = FT_TRUE) noexcept;
    static int32_t shutdown() noexcept;
    static int32_t begin_world_session() noexcept;
    static int32_t end_world_session() noexcept;
    static int32_t begin_frame() noexcept;
    static int32_t end_frame() noexcept;
    static ft_bool is_enabled() noexcept;
    static int32_t begin_scope(RuntimeAnalyticsScope scope) noexcept;
    static int32_t end_scope() noexcept;
#else
    static int32_t initialize(ft_bool = FT_TRUE, ft_bool = FT_TRUE) noexcept
    {
        return (FT_ERR_SUCCESS);
    }
    static int32_t shutdown() noexcept { return (FT_ERR_SUCCESS); }
    static int32_t begin_world_session() noexcept { return (FT_ERR_SUCCESS); }
    static int32_t end_world_session() noexcept { return (FT_ERR_SUCCESS); }
    static int32_t begin_frame() noexcept { return (FT_ERR_SUCCESS); }
    static int32_t end_frame() noexcept { return (FT_ERR_SUCCESS); }
    static ft_bool is_enabled() noexcept { return (FT_FALSE); }
    static int32_t begin_scope(RuntimeAnalyticsScope) noexcept
    {
        return (FT_ERR_SUCCESS);
    }
    static int32_t end_scope() noexcept { return (FT_ERR_SUCCESS); }
#endif
};

class RuntimeAnalyticsTimer
{
  public:
    explicit RuntimeAnalyticsTimer(RuntimeAnalyticsScope scope) noexcept
        : active_(RuntimeAnalytics::begin_scope(scope) == FT_ERR_SUCCESS)
    {
    }

    ~RuntimeAnalyticsTimer() noexcept { finish(); }
    RuntimeAnalyticsTimer(const RuntimeAnalyticsTimer &) = delete;
    RuntimeAnalyticsTimer &operator=(const RuntimeAnalyticsTimer &) = delete;

    void finish() noexcept
    {
        if (active_)
        {
            active_ = false;
            (void)RuntimeAnalytics::end_scope();
        }
    }

  private:
    bool active_;
};

#endif
