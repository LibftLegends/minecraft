#ifndef FRAME_PROFILER_HPP
# define FRAME_PROFILER_HPP

/*
 * A tiny wall-clock profiler for finding where a frame goes. Off unless the
 * environment variable FT_VOX_PROFILE is set; then `mark("name")` charges the
 * time since the previous mark to `name`, and every three seconds the average
 * milliseconds per frame of each section are printed to stderr. With
 * FT_VOX_PROFILE=2 the GPU renderer also waits for the GPU at each mark, so a
 * section's time is the real cost of its GPU work too (slower overall).
 */
class FrameProfiler
{
  public:
	static bool enabled() noexcept;
	/* True when GPU sections should wait for the GPU before marking. */
	static bool wait_for_gpu() noexcept;
	/* Starts a frame: whatever happened since the last mark is not counted. */
	static void begin_frame() noexcept;
	static void mark(const char *name) noexcept;
	/* Ends a frame; prints the report when it is due. */
	static void end_frame() noexcept;

  private:
	FrameProfiler();
};

#endif
