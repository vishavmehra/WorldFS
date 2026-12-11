# WorldFS — Environment and Configuration Template

| Field | Value |
| --- | --- |
| Document | `docs/env.template.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Variable names are proposals until the code that reads them exists |
| Owner / authority | The user. Real secret values are known only to the user |
| Edit policy | **This file never contains a real secret.** Add a variable here in the same change that makes code read it. Keep `.env.example` identical to section 3 |
| Related | `dependencies.md`, `models.md`, `config-thresholds.md`, `constraints.md` (secrets rules), `git-recovery.md` (if a secret leaks), `testing.md` |

---

# 0. Purpose

## 0.1 Why this document exists

WorldFS has settings in several places: the host's environment, files on the QNX image, command-line flags, and compile-time constants. Some are secret (API keys). Without one description:

- A key ends up in the repository, which is public by rule.
- A judge cannot run the walkthrough because a variable was assumed.
- An agent invents a variable name that nothing reads.
- The same setting gets defined in two places with different values.

## 0.2 What goes where

| Kind of setting | Lives in | Example | Secret? |
| --- | --- | --- | --- |
| Physical and timing constants | `qnx/common/config.h` (compile time) | Loop period, payload limit | No |
| Site rules | `/world/.wfs/rules` (run time, text) | "fragile not under heavy" | No |
| Scene and places | `tests/scenes/*.yaml`, loaded by the plant | Shelf position | No |
| Run mode | `/world/.wfs/mode` (run time) | `observe`, `simulate`, `act` | No |
| Process start options | Command-line flags in the start script | `wfs-tree --mount /world` | No |
| Host addresses and ports | Host environment (`.env`) and flags passed to QNX processes | Plant bridge port | No |
| Coprocessor mode and model choice | Host environment (`.env`) | `WFS_COPROC_MODE=replay` | No |
| API keys | Host environment (`.env`) only | `WFS_VLM_API_KEY` | **Yes** |

## 0.3 The five rules

| # | Rule |
| --- | --- |
| ENV-1 | No secret is ever committed, logged, printed, cached, or copied to the QNX image |
| ENV-2 | Everything works with no secrets at all (replay mode is the default) |
| ENV-3 | Every variable has a default that is safe |
| ENV-4 | A variable is defined in exactly one place and documented here |
| ENV-5 | The QNX side never reads API keys. Only the host coprocessor does |

---

# 1. Files

| File | Committed? | Contains |
| --- | --- | --- |
| `.env.example` | Yes | Every variable, with safe defaults and empty secrets. Identical to section 3 |
| `.env` | **No** (`.gitignore`) | The user's real values |
| `docs/env.template.md` | Yes | This file |
| `qnx/common/config.h` | Yes | Compile-time constants |
| `qnx/etc/worldfs.conf` | Yes | Run-time settings copied to the image |
| `qnx/etc/rules.default` | Yes | Default site rules |
| `qnx/etc/passwd.add`, `group.add` | Yes | Warehouse users and groups (no real passwords) |

---

# 2. Variable reference

## 2.1 Run mode and paths (host)

| Variable | Default | Values | Read by | Meaning |
| --- | --- | --- | --- | --- |
| `WFS_COPROC_MODE` | `replay` | `replay`, `local`, `hosted` | Coprocessor | Where labels and agent answers come from |
| `WFS_SCENE` | `tests/scenes/warehouse.yaml` | A path | Plant | Which scene to load |
| `WFS_PLANT_REALTIME` | `1` | `0`, `1` | Plant | `1` runs at wall-clock speed (walkthrough); `0` lock-step (tests) |
| `WFS_PLANT_RENDER` | `1` | `0`, `1` | Plant | Render camera frames; `0` uses ground truth (early days only) |
| `WFS_CACHE_DIR` | `data/cache` | A path | Coprocessor | Where caches are read and written |
| `WFS_REPLAY_DIR` | `data/replay/warehouse-small` | A path | Plant, tests | Recorded frames |
| `WFS_RESULTS_DIR` | `results` | A path | Tests | Where results are written |
| `WFS_LOG_LEVEL` | `info` | `error`, `warn`, `info`, `debug` | Host programs | Host log detail |

## 2.2 Network (host and QNX)

| Variable | Default | Read by | Meaning |
| --- | --- | --- | --- |
| `WFS_HOST_ADDR` | `10.0.2.2` | QNX start script | The host as seen from the QEMU guest. VERIFY for the chosen QEMU networking |
| `WFS_GUEST_ADDR` | `127.0.0.1` | Host programs | The guest as seen from the host (through forwarded ports) |
| `WFS_PLANT_CMD_PORT` | `47001` | `wfs-armdrv`, plant | UDP: commands to the plant |
| `WFS_PLANT_STATE_PORT` | `47002` | `wfs-armdrv`, plant | UDP: joint state from the plant |
| `WFS_CAMERA_PORT` | `47003` | `wfs-eyes`, plant | TCP: camera frames |
| `WFS_PLANT_ACTUATE_PORT` | `47005` | `wfs-tree` (via the plant actuator hook), `host/plant/actuate_cmd.py` | UDP or loopback: door and power commands to the plant. Loopback by default (D-143, D-148) |
| `WFS_IMAGINE_PORT` | `47006` | `wfs` imagination client, `host/plant/imagine_link.py` | UDP: the imagination service (what-if verdicts). Overrides the default in `qnx/imagine/imagine.h`; `0` asks for a free port in tests (D-148) |
| `WFS_COPROC_PORT` | `47004` | `wfs-eyes`, `wfs-ask`, coprocessor | TCP: the coprocessor line protocol |
| `WFS_DASH_PORT` | `47080` | Dashboard bridge | HTTP on the host, local only |
| `WFS_SSH_PORT` | `2222` | QEMU forward | Shell into the guest. VERIFY the stock image's method |
| `WFS_NFS_EXPORT` | *(empty)* | Start script | If set, export `/world` for the file-manager scene |

All listeners bind to the loopback interface or the emulator's private network. Nothing listens on a public interface.

## 2.3 Models (host only)

| Variable | Default | Secret | Read by | Meaning |
| --- | --- | --- | --- | --- |
| `WFS_VLM_PROVIDER` | *(empty)* | No | Coprocessor | A short name for the hosted provider chosen in `models.md` |
| `WFS_VLM_MODEL` | *(empty)* | No | Coprocessor | The model identifier |
| `WFS_VLM_BASE_URL` | *(empty)* | No | Coprocessor | The API endpoint |
| `WFS_VLM_API_KEY` | *(empty)* | **Yes** | Coprocessor | The key |
| `WFS_LLM_PROVIDER` | *(empty)* | No | Coprocessor | For the agent |
| `WFS_LLM_MODEL` | *(empty)* | No | Coprocessor | |
| `WFS_LLM_BASE_URL` | *(empty)* | No | Coprocessor | |
| `WFS_LLM_API_KEY` | *(empty)* | **Yes** | Coprocessor | |
| `WFS_LOCAL_VLM_URL` | `http://127.0.0.1:11434` | No | Coprocessor | A local runtime's endpoint, if `local` mode. VERIFY for the chosen runtime |
| `WFS_LOCAL_VLM_MODEL` | *(empty)* | No | Coprocessor | Local model name |
| `WFS_MODEL_TIMEOUT_S` | `20` | No | Coprocessor | Per request |
| `WFS_MODEL_MAX_PER_MIN` | `20` | No | Coprocessor | A self-imposed rate limit |
| `WFS_CACHE_WRITE` | `0` | No | Coprocessor | `1` to record answers into the cache (used by `make cache-*`) |

## 2.4 QEMU (host)

| Variable | Default | Meaning |
| --- | --- | --- |
| `WFS_QEMU_CORES` | `2` | Guest cores |
| `WFS_QEMU_MEM_MB` | `1024` | Guest memory |
| `WFS_QEMU_ACCEL` | `auto` | `auto`, `kvm`, `whpx`, `tcg`. VERIFY names for the host |
| `WFS_QEMU_DISPLAY` | `none` | Serial console only |
| `WFS_QEMU_EXTRA` | *(empty)* | Extra flags, for experiments |

## 2.5 Build (host)

| Variable | Default | Meaning |
| --- | --- | --- |
| `QNX_HOST`, `QNX_TARGET` | Set by the SDP's environment script | Do not set by hand |
| `QTARGET` | `gcc_ntox86_64` | Compiler target. VERIFY IN QNX 8.0 |
| `WFS_BUILD` | `release` | `release` or `debug` |

## 2.5a Real arm link and audit (added 2026-12-10)

| Variable | Default | Read by | Meaning |
| --- | --- | --- | --- |
| `WFS_ARM_TTY` | *(empty)* | `wfs-armdrv` with `--hw` | The serial device node of the real arm's link. VERIFY the QNX device name on the chosen board. Lands with the hardware-link batch: on branch `ai/opus-batch1` at 2026-12-10 10:22, not yet confirmed on main |
| `WFS_ARM_CAL` | *(empty)* | `wfs-armdrv` with `--hw` | The calibration file for the real arm. The image path is `/etc/worldfs-hw.cal` (lane L30). Same status as `WFS_ARM_TTY` |
| `WFS_AUDIT` | `/var/worldfs/audit.log` | `wfs audit verify` (`qnx/tools/wfs_audit_verify.c`) | The audit log to check |
| `WFS_AUDIT_KEY` | *(empty)* | `wfs audit verify` | The key file for the signed chain. Without a key only the plain hash chain can be checked |

`WFS_ARM_TTY` and `WFS_ARM_CAL` are not in the host `.env` example: the hardware link is QNX-side only.

---

# 3. `.env.example`

Copy to `.env`. With nothing changed, `make start` runs in replay mode.

```dotenv
# WorldFS host settings. Copy to .env. Never commit .env.
# With no changes, everything runs in replay mode: no key, no GPU.

# ---- Run mode ----------------------------------------------------------
WFS_COPROC_MODE=replay            # replay | local | hosted
WFS_SCENE=tests/scenes/warehouse.yaml
WFS_PLANT_REALTIME=1
WFS_PLANT_RENDER=1
WFS_CACHE_DIR=data/cache
WFS_REPLAY_DIR=data/replay/warehouse-small
WFS_RESULTS_DIR=results
WFS_LOG_LEVEL=info

# ---- Network (loopback / emulator network only) ------------------------
WFS_HOST_ADDR=10.0.2.2
WFS_GUEST_ADDR=127.0.0.1
WFS_PLANT_CMD_PORT=47001
WFS_PLANT_STATE_PORT=47002
WFS_CAMERA_PORT=47003
WFS_COPROC_PORT=47004
WFS_PLANT_ACTUATE_PORT=47005
WFS_IMAGINE_PORT=47006
WFS_DASH_PORT=47080
WFS_SSH_PORT=2222
WFS_NFS_EXPORT=

# ---- Hosted models (only if WFS_COPROC_MODE=hosted) --------------------
WFS_VLM_PROVIDER=
WFS_VLM_MODEL=
WFS_VLM_BASE_URL=
WFS_VLM_API_KEY=
WFS_LLM_PROVIDER=
WFS_LLM_MODEL=
WFS_LLM_BASE_URL=
WFS_LLM_API_KEY=

# ---- Local models (only if WFS_COPROC_MODE=local) ----------------------
WFS_LOCAL_VLM_URL=http://127.0.0.1:11434
WFS_LOCAL_VLM_MODEL=

# ---- Model call limits -------------------------------------------------
WFS_MODEL_TIMEOUT_S=20
WFS_MODEL_MAX_PER_MIN=20
WFS_CACHE_WRITE=0

# ---- QEMU --------------------------------------------------------------
WFS_QEMU_CORES=2
WFS_QEMU_MEM_MB=1024
WFS_QEMU_ACCEL=auto
WFS_QEMU_DISPLAY=none
WFS_QEMU_EXTRA=

# ---- Build -------------------------------------------------------------
WFS_BUILD=release
```

---

# 4. QNX-side run-time configuration

## 4.1 `qnx/etc/worldfs.conf`

Plain `key value` lines, read at start by the supervisor and passed to processes as flags. No secrets.

```
# /etc/worldfs.conf — run-time settings. No secrets here, ever.
mount            /world
arm_device       /dev/arm0
start_mode       observe
start_estop      1
host_addr        10.0.2.2
plant_cmd_port   47001
plant_state_port 47002
camera_port      47003
coproc_port      47004
state_dir        /var/worldfs
rules_file       /var/worldfs/rules
names_file       /var/worldfs/names
audit_file       /var/worldfs/audit.log
places_file      /etc/worldfs.places
```

| Key | Why it is run-time, not compile-time |
| --- | --- |
| `mount`, `arm_device` | A site may mount elsewhere; tests use a temporary path |
| `start_mode`, `start_estop` | Safe defaults (D-30); tests override |
| Addresses and ports | Depend on the emulator's network |
| File paths | Depend on the image |

## 4.2 Process flags

| Process | Flags | Notes |
| --- | --- | --- |
| `wfs-tree` | `--mount <path> --state <dir> [--static]` | `--static` serves a fixed tree for day-one tests |
| `wfs-referee` | `--rules <file>` | Re-reads on change |
| `wfs-plan` | *(none)* | |
| `wfs-ctrl` | `--arm <device>` | |
| `wfs-armdrv` | `--device <path> --host <addr> --cmd-port <n> --state-port <n> [--backend sim]` | The only process with the plant's address |
| `wfs-safety` | `--arm <device>` | |
| `wfs-scene` | `--places <file>` | |
| `wfs-eyes` | `--host <addr> --camera-port <n> --coproc-port <n> [--truth]` | `--truth` uses plant ground truth (early days; never in the video's perception scenes) |
| `wfs-ask` | `--host <addr> --coproc-port <n>` | |

Every process accepts `--help` and `--version`.

## 4.3 Warehouse users and groups

| User | Groups | Purpose in the walkthrough |
| --- | --- | --- |
| `root` | — | Administration only; not used for moves |
| `stock` | `stock` | Owns ordinary parts |
| `vishav` | `stock` | The operator in the video |
| `lead` | `stock`, `supervisor` | May move controlled items |
| `agent` | `stock` | The account the AI agent runs as |

No real passwords are committed. The image uses whatever the stock image's login method is; **VERIFY** how users are added with `mkqnximage`. If the operator's name should not appear in the video, use `operator` instead and update `walkthrough.md`.

---

# 5. Secrets

## 5.1 What counts as a secret

| Secret | Where it may exist |
| --- | --- |
| Hosted model API keys | The user's `.env`; the provider's own dashboard |
| Any account password or token | The user's password manager |
| The QNX account credentials | The user only |

## 5.2 Where a secret must never appear

| Place | Guard |
| --- | --- |
| The repository, any branch, any commit | `.gitignore`; pre-commit scan |
| `data/cache/*.json` | The cache writer stores only the fields in `assets.md` 13b |
| Logs, console output, error messages | The coprocessor redacts headers; never prints the environment |
| The QNX image | ENV-5; the image build copies no `.env` |
| Screenshots, the video | Clear the terminal; never `cat .env` or `env` on camera |
| A message to an AI agent | Do not paste keys into prompts |
| The Devpost page | — |

## 5.3 How the coprocessor handles keys

- Reads the key from the environment once at start.
- Sends it only in the request header to the configured base URL.
- Refuses to start in `hosted` mode if the base URL is not HTTPS.
- Never writes the key anywhere.
- On an authentication error, reports "key rejected" without echoing it.

## 5.4 If a secret leaks

1. **Revoke it at the provider first.** Rotation is the fix; deletion from Git is not.
2. Create a new key; put it in `.env`.
3. Remove the secret from history (`git-recovery.md` has the procedure) and force-push only with the user's approval.
4. Check forks, caches and any pasted logs.
5. Record the incident in `bugs.md`.

---

# 6. Validation at start

Each program checks its settings and fails early with a clear message.

| Check | Message on failure |
| --- | --- |
| `WFS_COPROC_MODE` is one of the three | "WFS_COPROC_MODE must be replay, local or hosted" |
| `hosted` mode and a key is empty | "hosted mode needs WFS_VLM_API_KEY; or set WFS_COPROC_MODE=replay" |
| `hosted` mode and the base URL is not HTTPS | "refusing to send a key over a non-HTTPS URL" |
| `replay` mode and the cache file is missing | "no cache at data/cache/labels.json; run in hosted or local mode once, or fetch the committed cache" |
| A port is not a number in range | "WFS_CAMERA_PORT must be 1024 to 65535" |
| Two ports are equal | "WFS_PLANT_CMD_PORT and WFS_PLANT_STATE_PORT must differ" |
| The scene file is missing | "scene not found: <path>" |
| The cache's prompt version differs from the code's | "cache was built with prompt v2; code expects v3; rebuild with make cache-labels" |
| On QNX: `/etc/worldfs.conf` missing a required key | "worldfs.conf: missing key <name>" |

`make check-env` runs these on the host without starting anything.

---

# 7. Profiles

Ready-made combinations. Each is a few lines changed in `.env`.

| Profile | Changes from default | Used for |
| --- | --- | --- |
| `walkthrough` (default) | None | The video; a judge's run |
| `test` | `WFS_PLANT_REALTIME=0`, `WFS_LOG_LEVEL=warn` | `make test` |
| `truth` | `WFS_PLANT_RENDER=0`; `wfs-eyes --truth` | Days one and two, before perception |
| `record-cache` | `WFS_COPROC_MODE=hosted` (or `local`), `WFS_CACHE_WRITE=1`, keys set | `make cache-labels`, `make cache-agent`; run by the user |
| `timing` | `WFS_PLANT_RENDER=0`, `WFS_QEMU_CORES` as decided on day one | Timing runs with the least host load |
| `filemanager` | `WFS_NFS_EXPORT=/world` | Scene 6 |

The test and walkthrough scripts set these themselves; nobody edits `.env` between runs.

---

# 8. Precedence

When the same setting could come from several places:

1. A command-line flag wins.
2. Then the environment (`.env` loaded by the start script; a real environment variable overrides `.env`).
3. Then `worldfs.conf` (QNX side).
4. Then the built-in default.

Compile-time constants in `config.h` are not overridable at run time, on purpose: physical limits should not be changeable by an environment variable.

---

# 9. What is deliberately not configurable

| Fixed | Why |
| --- | --- |
| Payload, joint, speed and workspace limits | Safety; changing them is a reviewed code change |
| The loop period | The timing claim |
| Staleness limit, verification tolerance | Correctness |
| The errno mapping | Part of the filesystem contract |
| Process priorities | The real-time argument |
| Which process may talk to the arm | Safety |

---

# 10. Adding a variable

1. Is it a secret? Then host only, section 2.3 style, ending in `_KEY` or `_TOKEN`.
2. Is it a physical limit? Then it is not a variable; it goes in `config.h`.
3. Name: `WFS_<AREA>_<THING>`, upper-case, units in the name if any (`_MS`, `_S`, `_MB`).
4. Give it a safe default.
5. Add it to section 2 and section 3, and to `.env.example`, in the same commit as the code that reads it.
6. Add a validation check (section 6) if a wrong value could mislead.

---

# 11. Troubleshooting

| Symptom | Likely cause | Fix |
| --- | --- | --- |
| `make start` says no cache | Fresh clone without the committed cache, or the path changed | Check `WFS_CACHE_DIR`; pull the cache files |
| Objects all named `object-<n>` | Coprocessor not reachable, or replay cache misses | Check `WFS_COPROC_PORT`; check the scene matches the cache |
| The arm does not move; driver reports link timeout | Wrong `WFS_HOST_ADDR` or ports; firewall | From the guest, test reaching the host; on Windows allow the plant through the firewall for local networks |
| "key rejected" | Wrong or expired key | New key in `.env` |
| Works in replay, fails in hosted | Rate limit or model name | Lower `WFS_MODEL_MAX_PER_MIN`; check the model identifier on the provider's page |
| QEMU is very slow | No acceleration | `WFS_QEMU_ACCEL`; see `performance.md` |
| `.env` changes have no effect | A real environment variable overrides it | `unset` it, or check the shell profile |
| The file manager shows nothing | Export not enabled or blocked | `WFS_NFS_EXPORT`; firewall; or cut the scene |

---

# 11b. Reference sketches

## Loading `.env` on the host (no dependency)

```python
# host/common/env.py — sketch. Standard library only.
import os, pathlib

SECRET_SUFFIXES = ("_KEY", "_TOKEN", "_SECRET")

def load_env(path=".env"):
    p = pathlib.Path(path)
    if p.exists():
        for raw in p.read_text(encoding="utf-8").splitlines():
            line = raw.split("#", 1)[0].strip()
            if not line or "=" not in line:
                continue
            k, v = line.split("=", 1)
            os.environ.setdefault(k.strip(), v.strip())   # real env wins

def get(name, default=None, choices=None, cast=str):
    v = os.environ.get(name, default)
    if v is None or v == "":
        return default
    v = cast(v)
    if choices and v not in choices:
        raise SystemExit(f"{name} must be one of: {', '.join(choices)}")
    return v

def describe(name):
    """For logs: never the value of a secret."""
    v = os.environ.get(name, "")
    if name.endswith(SECRET_SUFFIXES):
        return f"{name}=<set>" if v else f"{name}=<empty>"
    return f"{name}={v}"
```

## `make check-env`

```python
# tools/check_env.py — sketch
from host.common.env import load_env, get
load_env()
mode = get("WFS_COPROC_MODE", "replay", choices=("replay", "local", "hosted"))
ports = {n: get(n, cast=int) for n in (
    "WFS_PLANT_CMD_PORT", "WFS_PLANT_STATE_PORT", "WFS_CAMERA_PORT",
    "WFS_COPROC_PORT", "WFS_DASH_PORT")}
for n, p in ports.items():
    if not (1024 <= p <= 65535):
        raise SystemExit(f"{n} must be 1024 to 65535")
if len(set(ports.values())) != len(ports):
    raise SystemExit("ports must all differ")
if mode == "hosted":
    url = get("WFS_VLM_BASE_URL", "")
    if not get("WFS_VLM_API_KEY"):
        raise SystemExit("hosted mode needs WFS_VLM_API_KEY; or set WFS_COPROC_MODE=replay")
    if not url.startswith("https://"):
        raise SystemExit("refusing to send a key over a non-HTTPS URL")
print("environment ok:", mode)
```

## Reading `worldfs.conf` on QNX

```c
/* qnx/common/conf.c — sketch. "key value" per line; '#' starts a comment. */
int conf_get(const char *path, const char *key, char *out, size_t n)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    int found = -1;
    while (fgets(line, sizeof line, f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char k[64], v[160];
        if (sscanf(line, "%63s %159s", k, v) == 2 && strcmp(k, key) == 0) {
            snprintf(out, n, "%s", v);
            found = 0;
            break;
        }
    }
    fclose(f);
    return found;
}
```

This is start-up code. It is never called from the control loop.

## `.gitignore` lines for settings

```gitignore
.env
.env.*
!.env.example
*.key
*.pem
```

---

# 11c. Worked example: switching to a hosted model to build the cache

The user does this once, on day three, not an agent.

1. Choose the provider and model in `models.md`; read its terms.
2. Create a key in the provider's dashboard.
3. In `.env`: set `WFS_VLM_PROVIDER`, `WFS_VLM_MODEL`, `WFS_VLM_BASE_URL`, `WFS_VLM_API_KEY`.
4. Run `make check-env`. It should print "environment ok: replay" (the mode is still replay).
5. Run `make cache-labels`. The target sets `WFS_COPROC_MODE=hosted` and `WFS_CACHE_WRITE=1` for that run only.
6. Open `data/cache/labels.json`. Check: labels look right; the `_meta` block names the model and date; **no key, no header, no account ID** anywhere in the file.
7. Commit the cache. `.env` stays untracked.
8. Run `make start` with the default mode. Names appear with no network.

If step 6 shows anything secret, do not commit; fix the cache writer first.

---

# 12. Checklist

Before each push:

- [ ] `git status` shows no `.env`.
- [ ] `git grep -nE "(API_KEY|TOKEN|SECRET)=.+"` finds nothing with a value.
- [ ] `.env.example` matches section 3.
- [ ] Every variable the code reads is in section 2.

Before recording:

- [ ] `WFS_COPROC_MODE` is what the narration says.
- [ ] The terminal history has no `export …KEY=…` line.
- [ ] No window shows `.env`.

Before submitting:

- [ ] A clean clone with the unmodified `.env.example` copied to `.env` runs `make start`.

---

# 13. Instructions for AI agents

- Never ask the user to paste a key into the conversation. Tell them which variable to set in `.env`.
- Never print, log, or echo the value of any variable whose name ends in `_KEY`, `_TOKEN` or `_SECRET`. When debugging, print only whether it is set.
- Never create a file that contains a real key. `.env.example` has empty values for secrets.
- Do not invent a variable. If code needs a new setting, follow section 10 and update this file in the same change.
- Do not make a physical limit configurable at run time.
- Do not copy `.env` into the image, a container, a cache, or an archive.
- If you find a secret in the repository or in output, stop and tell the user immediately; point them to section 5.4.
- Environment bookkeeping is Haiku work.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `dependencies.md` | What needs these settings |
| `models.md` | Which providers and models the model variables refer to |
| `config-thresholds.md` | Compile-time constants |
| `constraints.md` | The secrets rules and the pre-commit hook |
| `git-recovery.md` | Removing a leaked secret from history |
| `testing.md` | The `test` and `timing` profiles |
| `assets.md` | Cache file format |
| `performance.md` | QEMU settings |
