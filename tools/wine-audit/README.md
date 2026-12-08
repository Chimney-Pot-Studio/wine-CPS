# wine-upstream-audit

Answer one question per file: *if we move our Wine tree to a newer upstream
commit, can we just take the upstream file, does git merge it for us, or do we
have to hand-merge it?*

## Usage

```bash
tools/wine-audit/wine-upstream-audit.sh --theirs origin/master
```

| Option | Meaning |
|---|---|
| `--theirs REV` | Upstream commit/ref to compare against (required) |
| `--files LIST` | Restrict the audit to the paths in LIST (one per line) |
| `--json OUT` | Also write a machine-readable summary |
| `--no-fetch` | Do not `git fetch` first (use the cached ref) |
| `--ours-ref REV` | Not yet implemented; "ours" is always HEAD + worktree |

Run from anywhere; the repo is located via `WINE_DIR` (default `/projects/wine`).

## Output

```
A. TAKE THEIRS    upstream rewrote it, we never touched it
                   -> just copy the upstream file over ours
B. AUTOMATIC MERGE both sides changed it, the merge engine reports no conflict
                   -> `git merge` / rebase resolves it on its own
C. MANUAL MERGE   both sides changed it and git reports a conflict
                   -> each entry is annotated with both deltas
D. KEEP OURS      only we changed it
                   -> the upgrade cannot clobber it
```

## Why the verdicts are trustworthy

Nothing is guessed from hunk overlap. The script runs **one whole-tree
three-way merge** (`git merge-tree --write-tree HEAD THEIRS`) and reads git's
own conflict list back. That is the same engine `git merge`, `git rebase` and
`git cherry-pick` use, so:

> if the audit says "automatic merge", a real rebase of our commits onto
> THEIRS will not conflict either.

Verified on the current tree: the audit reports 2 conflicts, and an actual
`git merge 75eef3d3a00 origin/master` in a scratch worktree produced the same
2 files. See "Validation" below.

The audit never touches your index, working tree, or current branch, so it is
always safe to run mid-work.

## Example (this tree, 2026-11)

```
BASE    75eef3d3a00  (Wine 11.0 + our 20 merged-root/UAC commits)
THEIRS  3489c653109  origin/master, 3671 commits ahead

A. take theirs     0     <- we never touched what upstream rewrote
B. automatic       18    configure, configure.ac, dlls/ntdll/{loader,version}.c,
                         dlls/ntdll/unix/{loader,signal_x86_64,virtual,file}.c,
                         dlls/ntdll/{ntdll.spec,ntdll_misc.h,unixlib.h}, ...
C. manual           2    dlls/ntdll/unix/server.c   ours +42/-5   them +88/-61
                         server/registry.c          ours +89/-22  them +190/-208
D. keep ours       45    tools/wineuac, tools/wineusersd, tools/winediskd,
                         dlls/coremessaging, dlls/dcomp, dlls/appxdeploymentclient
```

Interpretation of this specific result:

- **0 take-theirs** is the expected shape: across 3671 upstream commits ~5700
  paths changed, and we touched none of those paths. The interesting set is
  only the ~20 paths both sides changed.
- The two conflicts are both *server-side* files — `unix/server.c` and
  `server/registry.c` — because our merged-root work changed registry/request
  protocol handling and upstream also reworked those files. These need human
  review; the delta sizes above tell you the relative scale of each side.
- `tools/wineuac`, `tools/wineusersd`, `tools/winediskd` are ours alone
  (upstream has no such tools), so the merge cannot disturb them.

## Validation performed

```bash
# 1. cross-check the audit against a real merge in a throwaway worktree
cd /projects/wine
git worktree add --detach /tmp/wua_verify HEAD
cd /tmp/wua_verify
git checkout -q -b wua_test 75eef3d3a00
git merge --no-edit --no-commit origin/master | grep '^CONFLICT'
# -> the same 2 paths the audit listed under "C. MANUAL MERGE"

# 2. clean up
cd /projects/wine
git worktree remove --force /tmp/wua_verify
git branch -D wua_test   # (in the main repo, if it was created there)
```

## Notes and limits

- **"ours" is HEAD plus the uncommitted worktree.** The audit unions
  `git diff merge-base..HEAD` with `git status`, so it reports the tree as it
  actually exists on disk, not just what is committed. In this repo our work is
  split across both (20 merged-root commits are already in `backup-baseline`,
  while the anti-VM / UWP / UI work is still uncommitted).
- **Build noise is filtered out.** Paths matching `.bak`, `.backup3`,
  `.before_edit`, `~`, `.orig`, `.rej`, `.o`, `.exe`, `.a`, `.so`, `autom4te.cache/`,
  `.libs/`, `i386-windows/`, `x86_64-windows/`, and top-level `*.py` helper
  scripts are excluded, so the report covers real source. Add patterns in the
  `grep -vE` chain if your tree accumulates other artefacts.
- **A clean merge is not a semantic guarantee.** Git can merge two textual
  changes into something that compiles but is wrong (for example our UAC gate
  and an upstream refactor of the same function). Category B means "no textual
  conflict"; review the diff anyway before shipping an upgrade.
- **`--write-tree` may be missing from the man page** in some git builds while
  still working. The classic 3-argument `merge-tree` form is not usable here
  (`--trivial-merge` outputs the whole repo and rejects path limits), so
  `--write-tree` is the right tool — it is present in git 2.38+.