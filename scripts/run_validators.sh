#!/bin/sh
# Runs every headless validator one by one and prints which passed and which
# failed. The tests binary has to be built first (make tests). The lighting
# harness is skipped by default because it is a known failure (see
# remaining.md); give --all to include it.
#
# usage: scripts/run_validators.sh [--all] [extra validator flags...]
set -u

repository=$(cd "$(dirname "$0")/.." && pwd)
binary="$repository/build/bin/automated_tests"
include_known_failures=0

if [ "${1:-}" = "--all" ]; then
	include_known_failures=1
	shift
fi
if [ ! -x "$binary" ] && [ -x "$binary.exe" ]; then
	binary="$binary.exe"
fi
if [ ! -x "$binary" ]; then
	printf 'Build the tests first: make tests\n' >&2
	exit 2
fi
if [ "$#" -gt 0 ]; then
	flags="$*"
else
	{
		flags="--validate-camera-speed --validate-collision --validate-block-edit
--validate-camera-interaction --validate-visible-distance
--validate-terrain-determinism --validate-world-scale --validate-caves
--validate-biomes --validate-hostile-mobs --validate-clouds --validate-sky
--validate-player-movement --validate-audio --validate-stereo
--validate-interface --validate-animation --validate-crafting
--validate-bow --validate-villages --validate-plants --validate-fluids
--validate-blocks --validate-terrain-configuration --validate-world-revision
--validate-item-catalog --validate-world-items --validate-wheat-crop
--validate-transaction-journal --validate-regeneration-cards
--validate-async-generation --validate-network-repair
--validate-renderer-publication"
		if [ "$include_known_failures" -eq 1 ]; then
			flags="$flags --validate-lighting-harness"
		fi
	}
fi

# Each validator runs from a scratch copy of the tree's top level with its own
# empty saves/, so worlds left by earlier runs cannot change the outcome.
scratch=$(mktemp -d "${TMPDIR:-/tmp}/ft_vox_validate.XXXXXX")
trap 'rm -rf "$scratch"' EXIT INT TERM
for entry in $(ls -A "$repository"); do
	case "$entry" in
		.git|.github|.deps|saves|build_logs|build|Libft) ;;
		*) ln -s "$repository/$entry" "$scratch/$entry" 2>/dev/null \
			|| cp -R "$repository/$entry" "$scratch/$entry" ;;
	esac
done
cd "$scratch" || exit 2

passed=0
failed=0
failures=""
for flag in $flags; do
	if "$binary" "$flag" >"$scratch/last.log" 2>&1; then
		passed=$((passed + 1))
		printf 'ok      %s\n' "$flag"
	else
		failed=$((failed + 1))
		failures="$failures $flag"
		printf 'FAILED  %s\n' "$flag"
		tail -n 5 "$scratch/last.log"
	fi
done
printf '%d passed, %d failed\n' "$passed" "$failed"
[ "$failed" -eq 0 ]
