#!/bin/sh
# Looks through the game's own sources (src/ and main.cpp, not Libft) for
# things that only work on one platform: hard-coded temporary or home paths,
# POSIX-only headers and calls, shell commands. Platform code belongs in
# Libft's Compatebility module, behind its own #if.
#
# usage: scripts/check_portability.sh      exits 1 when something is found
set -u

cd "$(dirname "$0")/.." || exit 2
status=0

# Files that are allowed to know about platforms, and why:
#   FreeTypeFontBackend.cpp  looks for a font in every platform's usual place
#   ft_vox.hpp               the one place that includes the platform headers
#   src/platform/            window and launch support
#   SystemMemoryInfo.cpp     asks each platform how much memory there is
#   LightingTestHarness.cpp  a test helper with one Windows-only branch
#   GameSession.cpp:37       a macOS-only include
ALLOWED='src/font/FreeTypeFontBackend.cpp|src/ft_vox.hpp|src/platform/|src/diagnostics/SystemMemoryInfo.cpp|src/validators/LightingTestHarness.cpp|src/app/GameSession.cpp:37:'

# pattern, explanation
check()
{
	found=$(grep -rnE --include='*.cpp' --include='*.hpp' --include='*.mm' \
		"$1" src main.cpp 2>/dev/null | grep -Ev "$ALLOWED")
	if [ -n "$found" ]; then
		printf '%s\n  %s\n' "NOT PORTABLE: $2" "$(printf '%s\n' "$found" | head -n 8)"
		status=1
	fi
}

check '"/tmp|/tmp/' "a hard-coded /tmp (use std::filesystem::temp_directory_path())"
check '"/(Users|home|var|etc|usr|opt)/|"[A-Za-z]:[/\\]' "a hard-coded absolute path"
check '#[[:space:]]*include[[:space:]]*<(unistd|dirent|termios|fcntl|poll|dlfcn|sys/[a-z_]+|windows|winsock2|direct|io)\.h>' "a platform-only header (keep it in Libft's Compatebility module)"
check '[^_a-zA-Z](system|popen|fork|execv|execl|execvp|usleep|getpid)[[:space:]]*\(' "a POSIX or shell call"
check 'getenv[[:space:]]*\([[:space:]]*"(HOME|USERPROFILE|TMPDIR|TEMP|PATH)"' "a platform-specific environment variable"
check '[^_a-zA-Z](strcasecmp|strncasecmp|stricmp|strnicmp|ssize_t|off_t)[^_a-zA-Z]' "a function or type that is not in standard C++"
check '#[[:space:]]*(ifdef|if defined\(|ifndef)[[:space:]]*\(?(__linux__|__APPLE__|_WIN32|__unix__|__MACH__)' "platform #if in game code (put it behind Libft's Compatebility module)"

if [ "$status" -eq 0 ]; then
	printf 'No platform-specific code found in the game sources.\n'
fi
exit "$status"
