#!/bin/sh
# Runs the validators from a scratch directory that links to the repository
# but has its own empty saves/, so stale worlds in the repository's saves/
# (left by earlier runs or by playing) cannot make validators like
# world-revision fail.
#
# usage: scripts/validate_clean.sh [validator flags]   (default: --validate-all)
set -eu

repository=$(cd "$(dirname "$0")/.." && pwd)
scratch=$(mktemp -d "${TMPDIR:-/tmp}/ft_vox_validate.XXXXXX")
trap 'rm -rf "$scratch"' EXIT INT TERM

for entry in $(ls -A "$repository"); do
	case "$entry" in
		.git|saves|build_logs) ;;
		*) ln -s "$repository/$entry" "$scratch/$entry" ;;
	esac
done
cd "$scratch"
if [ "$#" -eq 0 ]; then
	set -- --validate-all
fi
exec "$repository/build/bin/automated_tests" "$@"
