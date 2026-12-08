#!/usr/bin/env bash
# wine-upstream-audit — decide, per file, whether upgrading our Wine to a new
# upstream commit can take the upstream file verbatim ("take theirs"), needs an
# automatic merge, needs a hand merge, or is safe because upstream never
# touched it.
#
#   BASE   the upstream commit our tree grew from (ours = BASE..HEAD + worktree)
#   THEIRS the upstream commit we want to move to
#
# Classification is not guessed from hunk overlap — it is decided by git's own
# three-way merge engine, the same machinery `git rebase` / `git cherry-pick`
# would use. If the whole-tree merge reports no conflict for a path, a rebase
# of our commits on top of THEIRS will not conflict either.
#
# Usage:
#   ./wine-upstream-audit.sh --theirs origin/master [--files LIST]
#                            [--json OUT] [--no-fetch] [--ours-ref REV]
#
# Exit codes: 0 ok, 1 usage/setup error, 2 nothing to compare.

set -uo pipefail

WINE_DIR="${WINE_DIR:-/projects/wine}"
: "${TMPDIR:=/tmp}"
export TMPDIR
THEIRS=""
OURS_REF=""
FILES_LIST=""
JSON_OUT=""
DO_FETCH=1

while [[ $# -gt 0 ]]; do
  case "$1" in
    --theirs)   THEIRS="$2"; shift 2 ;;
    --ours-ref) OURS_REF="$2"; shift 2 ;;
    --files)    FILES_LIST="$2"; shift 2 ;;
    --json)     JSON_OUT="$2"; shift 2 ;;
    --no-fetch) DO_FETCH=0; shift ;;
    -h|--help)  sed -n '2,22p' "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 1 ;;
  esac
done

[[ -n "$THEIRS" ]] || { echo "error: --theirs is required (e.g. origin/master)" >&2; exit 1; }
cd "$WINE_DIR" || exit 1
git rev-parse --git-dir >/dev/null 2>&1 || { echo "error: $WINE_DIR is not a git repo" >&2; exit 1; }

# ---------------------------------------------------------------- refs ------
HEAD_REV="$(git rev-parse HEAD)"
BASE_MSG="$(git log -1 --format='%h %s' "$HEAD_REV")"

if [[ $DO_FETCH -eq 1 && "$THEIRS" == origin/* ]]; then
  echo "[fetch] updating $THEIRS ..."
  git fetch "${THEIRS%%/*}" --quiet 2>/dev/null || echo "[fetch] offline, using the cached ref"
fi
THEIRS_REV="$(git rev-parse "$THEIRS" 2>/dev/null)" || { echo "error: bad --theirs '$THEIRS'" >&2; exit 1; }
THEIRS_MSG="$(git log -1 --format='%h %s' "$THEIRS_REV")"

MERGE_BASE="$(git merge-base "$HEAD_REV" "$THEIRS_REV")"
AHEAD="$(git rev-list --count "$MERGE_BASE".."$THEIRS_REV")"

# ------------------------------------------------------- the change set ----
# "Ours" is the union of what we committed since BASE and what is still
# uncommitted in the worktree, so the audit reflects the tree as it exists.
git diff --name-only "$MERGE_BASE" "$HEAD_REV" > "$TMPDIR/.wua_a" 2>/dev/null || true
git status --porcelain 2>/dev/null | awk '{print $NF}' > "$TMPDIR/.wua_b" || true
# Drop build artefacts and one-off helper scripts: they are not part of the
# Wine tree and would only pad the report.
sort -u "$TMPDIR/.wua_a" "$TMPDIR/.wua_b" | sed '/^$/d' \
  | grep -vE '(^|/)(autom4te\.cache|\.libs)(/|$)|~$|\.orig$|\.rej$|\.py$' \
  | grep -vE '.(bak|backup[0-9]*)$' \
  | grep -vE '.(bak2|bak3|before_edit2?|orig|rej)$' \
  | grep -vE '.(o|exe|a|so)$' \
  | grep -vE '/(i386|x86_64|aarch64|arm)-(windows|unix)/$' \
  > "$TMPDIR/.wua_ours"

rm -f "$TMPDIR/.wua_a" "$TMPDIR/.wua_b"

if [[ -n "$FILES_LIST" ]]; then
  grep -xF -f "$FILES_LIST" "$TMPDIR/.wua_ours" > "$TMPDIR/.wua_f" || true
  mv "$TMPDIR/.wua_f" "$TMPDIR/.wua_ours"
fi

TOTAL_OURS="$(wc -l < "$TMPDIR/.wua_ours")"
[[ "$TOTAL_OURS" -gt 0 ]] || { echo "no local changes relative to $MERGE_BASE" >&2; exit 2; }

echo "=============================================================="
echo " Wine upstream audit"
echo "--------------------------------------------------------------"
echo " BASE    $BASE_MSG"
echo " THEIRS  $THEIRS_MSG"
echo " base of comparison: ${MERGE_BASE:0:12}"
echo " upstream commits ahead: $AHEAD"
echo " our changed paths: $TOTAL_OURS"
echo "=============================================================="

# ------------------------------------------- the authoritative merge test ---
# One whole-tree merge gives us the exact git verdict for every path at once,
# without ever touching the index or our working tree.
git merge-tree --write-tree "$HEAD_REV" "$THEIRS_REV" > "$TMPDIR/.wua_mt" 2>&1
MT_RC=$?

# The first line is the result tree oid (0<tree> when conflicts exist).
MT_TREE="$(head -1 "$TMPDIR/.wua_mt")"

# Conflicted paths appear as "100644 <oid> <stage>	<path>" lines; stage 1/2/3
# entries share the same path, so de-duplicate by path.
sed -n 's/^[0-7]* [0-9a-f]\{40\} [0-9]\t//p' "$TMPDIR/.wua_mt" | sort -u > "$TMPDIR/.wua_conflicted"

# "CONFLICT (content): Merge conflict in <path>" is the human-readable form.
grep -oE 'CONFLICT \([^)]*\): Merge conflict in .*' "$TMPDIR/.wua_mt" 2>/dev/null \
  | sed 's/.*Merge conflict in //' | sort -u >> "$TMPDIR/.wua_conflicted"
sort -u "$TMPDIR/.wua_conflicted" -o "$TMPDIR/.wua_conflicted"
N_CONFLICT="$(wc -l < "$TMPDIR/.wua_conflicted")"

# --------------------------------------------------------------- classify ---
TAKE_THEIRS=()   # upstream changed, we did not -> overwrite with upstream
MERGE_OK=()      # both changed, merge engine says it merges cleanly
CONFLICT=()      # both changed, merge engine reports a conflict
OURS_ONLY=()     # only we changed -> nothing upstream can clobber

comm -13 "$TMPDIR/.wua_conflicted" "$TMPDIR/.wua_ours" > "$TMPDIR/.wua_notconf"

while IFS= read -r f; do
  [[ -e "$f" ]] || continue
  ours_touched=0; theirs_touched=0

  git diff --quiet "$MERGE_BASE" "$HEAD_REV" -- "$f" 2>/dev/null || ours_touched=1
  if git status --porcelain -- "$f" 2>/dev/null | grep -q .; then ours_touched=1; fi
  git diff --quiet "$MERGE_BASE" "$THEIRS_REV" -- "$f" 2>/dev/null || theirs_touched=1

  if [[ $theirs_touched -eq 0 ]]; then
    # Upstream did not change this path, so the upgrade cannot break it.
    OURS_ONLY+=("$f")
  elif [[ $ours_touched -eq 0 ]]; then
    # Only upstream changed it -> take theirs wholesale.
    TAKE_THEIRS+=("$f")
  else
    MERGE_OK+=("$f")
  fi
done < "$TMPDIR/.wua_notconf"

# Everything the merge engine flagged, restricted to what we actually touched.
while IFS= read -r f; do
  grep -qxF "$f" "$TMPDIR/.wua_ours" && CONFLICT+=("$f")
done < "$TMPDIR/.wua_conflicted"

rm -f "$TMPDIR/.wua_mt" "$TMPDIR/.wua_conflicted" "$TMPDIR/.wua_notconf" "$TMPDIR/.wua_ours"

# ----------------------------------------------------------------- report ---
hr() { printf '%s\n' "--------------------------------------------------------------"; }

sec() { printf '\n%s\n%s\n   %d file(s)\n%s\n' "$1" "$(hr)" "$3" "$(hr)" 2>/dev/null; }

echo
echo "A. TAKE THEIRS — upstream rewrote it, we never touched it"
echo "   ${#TAKE_THEIRS[@]} file(s)"
hr
printf '   %s\n' "${TAKE_THEIRS[@]:-}" | sed '/^   *$/d'

echo
echo "B. AUTOMATIC MERGE — both sides changed it, git merges it cleanly"
echo "   ${#MERGE_OK[@]} file(s)"
hr
printf '   %s\n' "${MERGE_OK[@]:-}" | sed '/^   *$/d'

echo
echo "C. MANUAL MERGE — both sides changed it, git reports a conflict"
echo "   ${#CONFLICT[@]} file(s)"
hr
if [[ ${#CONFLICT[@]} -gt 0 ]]; then
  # Annotate each conflicted path with both deltas so the work is scoped.
  for f in "${CONFLICT[@]}"; do
    o="$(git diff --shortstat "$MERGE_BASE" "$HEAD_REV" -- "$f" 2>/dev/null | tr -s ' ')"
    t="$(git diff --shortstat "$MERGE_BASE" "$THEIRS_REV" -- "$f" 2>/dev/null | tr -s ' ')"
    printf '   %s\n' "$f"
    printf '       ours: %s\n' "${o:-（未跟踪/未变更）}"
    printf '       them: %s\n' "${t:-（未变更）}"
  done
else
  echo "   (none)"
fi

echo
echo "D. KEEP OURS — only we changed it"
echo "   ${#OURS_ONLY[@]} file(s)"
hr
printf '   %s\n' "${OURS_ONLY[@]:-}" | sed '/^   *$/d'

echo
echo "=============================================================="
printf ' totals: take-theirs %d | auto-merge %d | manual %d | keep-ours %d\n' \
  "${#TAKE_THEIRS[@]}" "${#MERGE_OK[@]}" "${#CONFLICT[@]}" "${#OURS_ONLY[@]}"
echo "=============================================================="

if [[ -n "$JSON_OUT" ]]; then
  {
    echo '{'
    echo "  \"base\": \"$HEAD_REV\","
    echo "  \"theirs\": \"$THEIRS_REV\","
    echo "  \"merge_base\": \"$MERGE_BASE\","
    echo "  \"merge_tree\": \"$MT_TREE\","
    echo "  \"take_theirs\": [$(IFS=,; echo "${TAKE_THEIRS[*]:-}" | sed 's/,/","/g;s/^/"/;s/$/"/' | sed 's/""//')],"
    echo "  \"merge_ok\": [$(IFS=,; echo "${MERGE_OK[*]:-}" | sed 's/,/","/g;s/^/"/;s/$/"/' | sed 's/""//')],"
    echo "  \"conflict\": [$(IFS=,; echo "${CONFLICT[*]:-}" | sed 's/,/","/g;s/^/"/;s/$/"/' | sed 's/""//')],"
    echo "  \"keep_ours\": [$(IFS=,; echo "${OURS_ONLY[*]:-}" | sed 's/,/","/g;s/^/"/;s/$/"/' | sed 's/""//')]"
    echo '}'
  } > "$JSON_OUT"
  echo "json written to $JSON_OUT"
fi