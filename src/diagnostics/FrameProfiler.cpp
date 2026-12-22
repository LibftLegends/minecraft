#include "FrameProfiler.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
	static const int MAXIMUM_SECTIONS = 48;
	static const double REPORT_SECONDS = 3.0;

	struct Section
	{
		const char *name;
		double total_ms;
	};

	static int g_mode = -1;
	static Section g_sections[MAXIMUM_SECTIONS];
	static int g_section_count = 0;
	static std::chrono::steady_clock::time_point g_last;
	static std::chrono::steady_clock::time_point g_report_start;
	static uint64_t g_frames = 0U;
	static double g_frame_total_ms = 0.0;
	static double g_worst_ms = 0.0;

	static int mode() noexcept
	{
		if (g_mode < 0)
		{
			const char *value = std::getenv("FT_VOX_PROFILE");

			g_mode = (value == nullptr || value[0] == '\0' || value[0] == '0')
				? 0 : (value[0] == '2' ? 2 : 1);
		}
		return (g_mode);
	}
}

bool FrameProfiler::enabled() noexcept
{
	return (mode() != 0);
}

bool FrameProfiler::wait_for_gpu() noexcept
{
	return (mode() == 2);
}

void FrameProfiler::begin_frame() noexcept
{
	if (!enabled())
		return ;
	g_last = std::chrono::steady_clock::now();
	if (g_frames == 0U && g_section_count == 0)
		g_report_start = g_last;
}

void FrameProfiler::mark(const char *name) noexcept
{
	std::chrono::steady_clock::time_point now;
	double ms;
	int index = 0;

	if (!enabled())
		return ;
	now = std::chrono::steady_clock::now();
	ms = std::chrono::duration<double, std::milli>(now - g_last).count();
	g_last = now;
	while (index < g_section_count && g_sections[index].name != name
		&& std::strcmp(g_sections[index].name, name) != 0)
		++index;
	if (index == g_section_count)
	{
		if (g_section_count == MAXIMUM_SECTIONS)
			return ;
		g_sections[index].name = name;
		g_sections[index].total_ms = 0.0;
		++g_section_count;
	}
	g_sections[index].total_ms += ms;
	g_frame_total_ms += ms;
}

void FrameProfiler::end_frame() noexcept
{
	std::chrono::steady_clock::time_point now;
	double elapsed;

	if (!enabled())
		return ;
	++g_frames;
	now = std::chrono::steady_clock::now();
	elapsed = std::chrono::duration<double>(now - g_report_start).count();
	if (elapsed < REPORT_SECONDS || g_frames == 0U)
		return ;
	std::fprintf(stderr, "[Profile] %.1f fps, %.2f ms per frame\n",
		static_cast<double>(g_frames) / elapsed,
		elapsed * 1000.0 / static_cast<double>(g_frames));
	for (int index = 0; index < g_section_count; ++index)
	{
		std::fprintf(stderr, "[Profile]   %-18s %7.2f ms\n",
			g_sections[index].name,
			g_sections[index].total_ms / static_cast<double>(g_frames));
		g_sections[index].total_ms = 0.0;
	}
	(void)g_worst_ms;
	g_frames = 0U;
	g_frame_total_ms = 0.0;
	g_report_start = now;
}
