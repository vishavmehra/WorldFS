# WorldFS — Git and Recovery Guide

| Field | Value |
| --- | --- |
| Document | `docs/git-recovery.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. The repository does not exist yet; `git init` is the first task of 2026-12-09 |
| Owner / authority | The user owns the repository and is the only one who pushes with force, rewrites history, or deletes branches |
| Edit policy | Change on request. Add a recipe when a new kind of accident happens |
| Related | `constraints.md` (Git rules, pre-commit hook), `diff.md`, `bugs.md`, `env.template.md` (leaked secrets), `checklist.md`, `submission.md` (the tagged commit) |

---

# 0. Purpose

## 0.1 Why this document exists

AI agents make changes quickly, and sometimes wrongly. In a one-week build the cost of a mistake is not the mistake; it is the hour spent working out how to undo it, or the work destroyed by undoing it the wrong way. This file gives:

- A branching and commit routine that makes undo cheap.
- A recipe for each common accident.
- A short list of commands agents must not run without the user.

## 0.2 The principle

**Prefer commands that add history over commands that remove it.** `git revert` adds a commit that undoes another; nothing is lost. `git reset --hard` and `git push --force` destroy things. In this project the first kind is normal and the second kind needs the user.

## 0.3 Three states to keep straight

| Place | What is there | How to see |
| --- | --- | --- |
| Working tree | Files as they are on disk | `git status`, `git diff` |
| Index (staging) | What the next commit will contain | `git diff --staged` |
| History | Commits | `git log --oneline --graph` |
| Remote | What the public sees | `git log origin/main` |

Most accidents are confusion between these.

---

# 1. Repository set-up (day one)

```sh
cd "D:/Development/AI ML/WorldFS"
git init -b main
git config core.autocrlf false          # we control line endings with .gitattributes
git config pull.ff only                 # no surprise merges
git config user.name  "<name>"
git config user.email "<email>"
```

## 1.1 `.gitattributes`

```gitattributes
* text=auto
*.sh   text eol=lf
*.c    text eol=lf
*.h    text eol=lf
*.py   text eol=lf
*.md   text eol=lf
*.yaml text eol=lf
*.xml  text eol=lf
Makefile text eol=lf
*.png  binary
*.gif  binary
```

Why: the host is Windows, the target is QNX. A shell script with Windows line endings fails on QNX with a confusing error.

## 1.2 `.gitignore`

```gitignore
# build
build/
*.o
*.a
# QNX images and anything from the SDP
*.img
*.qcow2
output/
# python
.venv/
__pycache__/
*.pyc
# secrets
.env
.env.*
!.env.example
*.key
*.pem
# data
data/replay/*
!data/replay/warehouse-small/
# media
*.mkv
*.mov
*.mp4
# scratch and editor
scratch/
.vscode/
.idea/
*.swp
Thumbs.db
```

## 1.3 The pre-commit hook

Defined in `constraints.md`. Install it on day one:

```sh
cp tools/pre-commit .git/hooks/pre-commit && chmod +x .git/hooks/pre-commit
```

It blocks: secrets, forbidden includes under `qnx/`, forbidden calls in the control loop, files over the size limit, and Windows line endings in scripts.

## 1.4 First commit

```sh
git add CLAUDE.md qnx-evidence.md docs/ .gitignore .gitattributes
git commit -m "docs: documentation pack"
git tag docs-v1
```

## 1.5 The remote

Create a **public** repository (the rules require it by submission; making it public from the start avoids a last-day surprise, but private-until-ready is the user's choice). Add the licence file before the first push.

```sh
git remote add origin <url>
git push -u origin main --tags
```

---

# 2. Daily routine

## 2.1 Branches

| Branch | Purpose | Who merges |
| --- | --- | --- |
| `main` | Always builds; contract tests pass | The user, or an agent after review |
| `day<n>/<topic>` | One task: `day2/ik`, `day4/rename` | Merged when its test passes and review is done |
| `exp/<name>` | Experiments; may be thrown away | Never merged; useful parts are re-done cleanly |
| `fix/BUG-<n>` | A bug fix | After the guard test passes |

Short-lived. A branch older than a day is a warning sign.

## 2.2 The loop for one task

```sh
git switch main && git pull
git switch -c day2/ik
# ... work ...
git add -p                      # stage deliberately, hunk by hunk
git commit                      # message per diff.md section 2
make test                       # must pass
git switch main
git merge --no-ff day2/ik       # keeps the task visible in history
git push
git branch -d day2/ik
```

## 2.3 Checkpoints

| When | Do |
| --- | --- |
| Before an agent starts a task | The tree is clean (`git status` empty). If not, commit or stash first |
| Before touching a protected file | A commit, so the change is isolated |
| After each passing test | A commit |
| End of each session | Commit; push; entry in `diff.md` |
| End of each day, after the evening test run | `git tag day<n>-end`; push tags |
| Before recording | `git tag walkthrough-candidate` |
| The submitted commit | `git tag submission-v1` (never moved) |

Tags are free, permanent bookmarks. With a tag at the end of each day, the worst case is losing a day, never the week.

## 2.4 Stash, sparingly

```sh
git stash push -u -m "half-done ik smoothing"   # -u includes new files
git stash list
git stash pop
```

A stash is easy to forget. Prefer a commit on a branch. Never leave a stash at the end of a session; note it in `diff.md` if you must.

---

# 3. Recipes

Each: the situation, the safe command, what it does, and what not to do.

## 3.1 "I changed a file and want it back as it was"

```sh
git restore path/to/file            # discard working-tree changes to one file
```

**Destroys** the uncommitted changes in that file. Check `git diff path/to/file` first. If unsure, `git stash` instead.

## 3.2 "I staged something I did not mean to"

```sh
git restore --staged path/to/file   # unstage; the file's content is untouched
```

Safe.

## 3.3 "The last commit message is wrong" (not yet pushed)

```sh
git commit --amend -m "tree: correct message"
```

Safe if not pushed. If pushed, leave it; a wrong message is not worth rewriting public history.

## 3.4 "I forgot a file in the last commit" (not yet pushed)

```sh
git add forgotten.c
git commit --amend --no-edit
```

## 3.5 "The last commit is wrong; undo it but keep my changes" (not yet pushed)

```sh
git reset --soft HEAD~1             # commit gone; changes stay staged
```

Safe for local work. Not for pushed commits.

## 3.6 "A commit that is already pushed is wrong"

```sh
git revert <hash>                   # adds a new commit that undoes it
git push
```

This is the normal way. History stays intact; the undo is itself recorded.

## 3.7 "Several pushed commits are wrong"

```sh
git revert --no-commit <oldest>^..<newest>
git commit -m "revert: day3 perception changes (BUG-009)"
```

## 3.8 "A merge was a mistake" (pushed)

```sh
git revert -m 1 <merge-hash>        # -m 1 keeps main's side
```

## 3.9 "Everything worked yesterday evening"

```sh
git diff day2-end..HEAD --stat      # what changed since the tag
git switch -c rescue day2-end       # a branch at the good point; main untouched
make test
```

If the rescue branch is good, find the culprit with bisect (3.10) rather than abandoning a day's work.

## 3.10 "Something broke and I do not know which commit"

```sh
git bisect start
git bisect bad                      # current commit is bad
git bisect good day2-end            # this tag was good
# Git checks out a middle commit. Build, run the failing test, then:
git bisect good    # or: git bisect bad
# ...repeat until it names the first bad commit...
git bisect reset
```

Automated, when one command tells good from bad:

```sh
git bisect start HEAD day2-end
git bisect run sh -c 'make -s all && tools/run_one_test.sh c_verify_before_ok'
git bisect reset
```

Works well here because the plant runs in lock-step, so tests are repeatable.

## 3.11 "I committed to `main` but meant a branch" (not pushed)

```sh
git branch day3/track               # a branch at the current commit
git reset --hard origin/main        # main back to the remote  ← destructive; user runs it
git switch day3/track
```

The commit is safe on the new branch before `main` is moved.

## 3.12 "I deleted a branch I needed" or "I reset and lost commits"

```sh
git reflog                          # every place HEAD has been, for weeks
git switch -c recovered <hash-from-reflog>
```

The reflog is the safety net under all the destructive commands. Commits are rarely gone; they are just unnamed. **Uncommitted** work is not in the reflog. That is the reason to commit often.

## 3.13 "An agent left the tree in a mess"

```sh
git status                          # see it
git diff > ../mess.patch            # keep a copy outside the repository
git stash push -u -m "agent mess $(date +%F-%H%M)"
make test                           # confirm the clean tree is good
```

Then look at the stash calmly; take what is good with `git checkout stash@{0} -- path`.

## 3.14 "A merge has conflicts"

```sh
git status                          # lists conflicted files
# edit each: keep the right side between <<<<<<< ======= >>>>>>>
git add <file>
git merge --continue
# or give up:
git merge --abort
```

For a conflict in a protected file or in `ipc.h` / `shm.h`: stop; this is an Opus review, not a mechanical choice.

## 3.15 "A large file was committed" (not pushed)

```sh
git rm --cached big.mkv
echo "*.mkv" >> .gitignore
git commit --amend
```

If pushed: see 4.2; the user decides.

## 3.16 "Line endings are wrong on a script"

```sh
git add --renormalize .
git commit -m "build: normalise line endings"
```

## 3.17 "I need one commit from another branch"

```sh
git cherry-pick <hash>
```

## 3.18 "I want to see a file as it was"

```sh
git show day2-end:qnx/plan/ik.c > /tmp/ik_old.c
git log -p --follow -- qnx/plan/ik.c
```

## 3.19 "The generated file is out of date"

Do not hand-edit. Regenerate with the command in `assets.md` section 10 and commit the result with the kind `gen`.

---

# 4. Serious accidents

## 4.1 A secret was committed

Follow `env.template.md` section 5.4 in order. The essential point: **revoke the key first.** A key that reached a public remote must be treated as known to others, even if removed seconds later.

Then, to remove it from history (the user does this, or approves it):

```sh
# Not yet pushed: amend or reset the commit, then verify
git log -p -S'<a fragment of the key>' --all        # must print nothing

# Already pushed: history must be rewritten. Use a history-filter tool, then:
git push --force-with-lease origin main
```

After a rewrite every clone is stale; re-clone. Record the incident in `bugs.md` (S0).

## 4.2 A large or unlicensed file reached the remote

Same shape as 4.1 without the key rotation: remove from history, force-push with the user's approval, note it in `assets.md` and `bugs.md`.

## 4.3 The local repository is corrupt or lost

```sh
git clone <url> WorldFS-new
```

Everything pushed is safe. That is the reason to push at the end of every session. Then copy `.env` (never in Git) from the old folder or re-create it from `.env.example`.

## 4.4 The laptop fails

| Asset | Recovery |
| --- | --- |
| Code and docs | Clone on another machine |
| `.env` and keys | Re-create; keys from the provider's dashboard |
| The SDP | Reinstall with the same account |
| Raw video takes | The second copy (`checklist.md` O4) |
| Uncommitted work | Lost. Commit and push often |

## 4.5 Force-push went wrong

```sh
git reflog show origin/main         # what the remote-tracking ref was
git push --force-with-lease origin <good-hash>:main
```

Another clone may also hold the old history.

---

# 5. Commands agents must not run without the user

| Command | Why | Agent does instead |
| --- | --- | --- |
| `git push --force`, `--force-with-lease` | Rewrites public history | Ask |
| `git reset --hard` | Destroys uncommitted work | `git stash`; or ask |
| `git clean -fd`, `-fdx` | Deletes untracked files, including `.env` and `scratch/` | List with `git clean -n`; ask |
| `git rebase` on pushed commits | Rewrites history | `git merge` or `git revert` |
| `git branch -D` | Deletes unmerged work | `git branch -d` (refuses if unmerged) |
| `git tag -d`, moving a tag | Tags are bookmarks others rely on | New tag with a new name |
| `git checkout -- .` / `git restore .` | Discards everything | Restore one named file after showing the diff |
| `git commit --no-verify` | Skips the pre-commit hook | Fix what the hook found |
| `git filter-*`, history-rewriting tools | History | Ask |
| `git push` to any remote other than `origin` | Leaks | Ask |
| `git config --global …` | Changes the user's machine | Repository-local config only |
| Deleting `.git` | — | Never |
| Changing repository visibility, settings, or collaborators | The user's account | Ask |

"Ask" means: stop, say what you want to run and why, and wait.

---

# 6. What agents may do freely

| Action | Note |
| --- | --- |
| `git status`, `diff`, `log`, `show`, `blame`, `reflog` | Read-only |
| `git switch -c <branch>` | New branches are free |
| `git add -p`, `git commit` | On a task branch |
| `git stash push -u` | And say so in the report |
| `git revert <hash>` | The safe undo |
| `git merge --no-ff` of a reviewed task branch into `main` | After tests pass |
| `git push` (plain) of `main` and task branches | No force |
| `git tag <new-name>` | New names only |
| `git bisect` | Then `git bisect reset` |
| `git restore --staged` | Unstage |
| `git restore <one file>` | After showing the diff and saying so |

---

# 7. Protecting the submission

| Step | Command | When |
| --- | --- | --- |
| Tag the commit to be submitted | `git tag -a submission-v1 -m "QNX Global Hackathon 2026 submission"` | 2026-12-15 morning |
| Push it | `git push origin submission-v1` | Same |
| Verify on a clean clone | `git clone <url> /tmp/check && cd /tmp/check && git checkout submission-v1 && make start` | Before recording |
| Record the hash | In `submission.md` section 13 | After submitting |
| After the deadline | No force-push. No tag moves. Fixes on a branch | Until results |

If a fix is needed after tagging but before submitting: make the fix, tag `submission-v2`, re-verify, and submit that. Never move `v1`.

---

# 8. Working with several agents

| Rule | Why |
| --- | --- |
| One agent writes to the working tree at a time | Two writers produce a mess no merge can fix |
| A reviewing agent (Opus) reads; it does not edit | Review and implementation stay separate |
| If parallel work is truly needed, each agent gets its own worktree and branch | `git worktree add ../WorldFS-ik day2/ik` |
| Each agent states its starting commit in its report | So `diff.md` ranges are right |
| An agent that finds a dirty tree at start stops and reports | It may be someone's unfinished work |

---

# 9. Reading history usefully

```sh
git log --oneline --graph --decorate -20          # recent shape
git log --since="yesterday" --stat                # what changed since yesterday
git log -- qnx/ctrl/loop.c                        # history of a protected file
git log -S'WFS_VERIFY_TOL_M' -- qnx/              # when a constant's use changed
git log --grep='BUG-006'                          # commits for a bug
git blame -L 40,80 qnx/tree/connect.c             # who last touched these lines
git diff day3-end..day4-end -- qnx/common/        # interface changes in a day
git shortlog -sn                                  # commits per author
```

---

# 10. Quick reference

| I want to… | Command |
| --- | --- |
| See what I changed | `git status`, `git diff` |
| Throw away changes to one file | `git restore <file>` |
| Unstage | `git restore --staged <file>` |
| Undo the last local commit, keep changes | `git reset --soft HEAD~1` |
| Undo a pushed commit | `git revert <hash>` |
| Go back to last night to look | `git switch -c look day<n>-end` |
| Find the breaking commit | `git bisect` |
| Recover "lost" commits | `git reflog` |
| Park unfinished work | `git stash push -u -m "<note>"` |
| Get one file from the past | `git show <ref>:<path>` |
| Bookmark this point | `git tag <name>` |

---

# 11. Self-check before pushing

- [ ] `git status` is clean, or what is uncommitted is deliberate and noted.
- [ ] `make test` passed on this commit.
- [ ] `git diff origin/main --stat` shows only files the task was meant to touch.
- [ ] No `.env`, key, image, video or virtual environment is staged.
- [ ] The commit messages follow `diff.md` section 2.
- [ ] Protected files changed only with an approved plan and a review.
- [ ] `diff.md` has the session's entry.

---

# 12. Instructions for AI agents

- Start every task by running `git status`. If the tree is not clean, stop and report.
- Work on a task branch. Commit after each passing test.
- To undo, use `git revert` or restore a single named file. Do not use any command in section 5 without the user's explicit go-ahead in this conversation.
- Never bypass the pre-commit hook.
- Never move or delete a tag.
- If you believe history must be rewritten (a secret, a large file), stop and tell the user what happened and what you recommend; do not do it yourself.
- State the starting and ending commit hashes in your end-of-task report.
- Routine Git operations are Haiku work. A conflict in a protected or interface file goes to Opus.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `constraints.md` | Git rules and the pre-commit hook |
| `diff.md` | The per-session log and commit message format |
| `bugs.md` | Where an accident is recorded |
| `env.template.md` | The leaked-secret procedure |
| `submission.md` | The tagged commit and its record |
| `checklist.md` | Pre-push and submission checks |
| `assets.md` | What must never be committed |
| `CLAUDE.md` | The end-of-task report |
