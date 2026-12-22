#include "ProjectileClock.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>

namespace
{
	static std::atomic<long long> last_step_nanoseconds(0);

	static long long now_nanoseconds() noexcept
	{
		return (std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}
}

void ProjectileClock::mark_step() noexcept
{
	last_step_nanoseconds.store(now_nanoseconds());
}

double ProjectileClock::progress_between(double step_time_seconds,
	double now_seconds) noexcept
{
	/* Stay a little short of a whole step so an arrow that is about to hit
	 * something is never drawn through it. */
	return (std::max(0.0, std::min(0.9,
		(now_seconds - step_time_seconds) / STEP_SECONDS)));
}

double ProjectileClock::progress() noexcept
{
	const long long last = last_step_nanoseconds.load();

	if (last == 0)
		return (0.0);
	return (progress_between(static_cast<double>(last) / 1.0e9,
		static_cast<double>(now_nanoseconds()) / 1.0e9));
}
