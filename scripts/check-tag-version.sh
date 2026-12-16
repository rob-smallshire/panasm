#!/usr/bin/env bash
#
# Fail unless a release tag matches panasm's version, in both places it lives.
# To try it: scripts/check-tag-version.sh v0.1.0
set -euo pipefail
cd "$(dirname "$0")/.."

tag="${1:?usage: check-tag-version.sh TAG}"
project="$(sed -nE 's/^version = "([^"]+)"/\1/p' pyproject.toml | head -1)"
module="$(sed -nE 's/^__version__ = "([^"]+)"/\1/p' src/panasm/__init__.py)"

if [ "$tag" != "v$project" ] || [ "$project" != "$module" ]; then
  echo "tag $tag, pyproject.toml $project and panasm.__version__ $module do not agree" >&2
  exit 1
fi
echo "tag $tag matches the version"
