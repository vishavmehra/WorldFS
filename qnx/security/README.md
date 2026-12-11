# qnx/security: the WorldFS security policy

| Field | Value |
| --- | --- |
| Files | `worldfs.secpol`, `worldfs-image.secpol`, `secpollaunch-wfs_super_t.cfg`, `check_policy.sh` |
| Status | Grammar compiled by the SDK's `secpolcompile` (exit 0, no warning). **Never loaded into a running kernel.** Nothing here is measured on QNX |
| Protected | `worldfs.secpol` is a protected file (`docs/constraints.md` section 1): Opus reviews every change |

## What it enforces

- One security type per process (`wfs_tree_t`, `wfs_ctrl_t`, and so on), so a buggy process holds only its own rights.
- `/world` can be attached by `wfs-tree` only; the arm device path by `wfs-armdrv` only. With a policy installed, a path without an `allow_attach` rule cannot be attached at all.
- The arm's channel accepts connections from `wfs-ctrl` and `wfs-safety` only. This is the operating-system half of the single-door rule (I-4).
- Every channel connection WorldFS makes is listed; any other is refused.
- Abilities granted: `public_channel` (servers), `pathspace` (the two resource managers), `mem_lock` (ctrl and safety call `mlockall`), `spawn` (supervisor). No type has `setuid` or a way back to root.
- All nine processes run as one service account (uid and gid 5000). A uid per process would stop `wfs-plan` opening the trajectory block that `wfs-ctrl` creates with mode 0644, so the type is the isolation, not the uid.

## Where the syntax came from

Everything below is in the installed SDK (`~/qnx800/target/qnx/usr/help/eclipse/plugins`):
`com.qnx.doc.security.system/topic/manual/secpol_language.html` (type, allow, allow_attach, channel connect, attribute),
`.../abilities.html`, and `com.qnx.doc.neutrino.utilities/topic/s/secpolcompile.html`, `secpollaunch.html`, `secpolpush.html`, `secpolgenerate.html`.
`name_attach.html` says `name_attach()` needs `public_channel` but not `pathspace`.

## Check the grammar (host, needs the SDK)

```
source ~/qnx800/qnxsdp-env.sh
sh qnx/security/check_policy.sh
```

It compiles both policy files, and proves the compiler can fail (an undeclared type is refused). It prints `NOT RUN` and exits 2 when `secpolcompile` is not on the PATH. A pass proves the grammar, not that the policy is complete.

## What only a run can settle (VERIFY markers in the files)

1. The path `name_attach("wfs/tree")` registers, and whether its `allow_attach` rule needs a `name:` file-type prefix.
2. Rules that are missing or not needed. Use the policy generator rather than guessing (next section).
3. That `secpollaunch` leaves the child running as the service account and returns to the supervisor.
4. Which type each boot script and login runs as, because the rules for `settypeid` and for the user consoles name those types.

## Generate and tighten on a booted image (mkqnximage)

`tools/mkimage.sh` builds the image without a policy today; the two flags below are added there (lane L20 owns that file). From `com.qnx.doc.security.system/topic/manual/mkqnximage_secpol.html`:

1. Build with the generator on and our policy as the starting point: `mkqnximage --secpol=open --policy=<policy text> --build --run`.
   `<policy text>` is the image's own policy followed by `worldfs.secpol` and `worldfs-image.secpol`. The package "Security - Security Policy - Support" must be installed.
2. Start the processes with their types: `on -T wfs_tree_t -u 5000:5000 wfs-tree`, and so on. (`on -T` is documented in `on.html`.) Run one `mv`.
3. Read `/dev/secpolgenerate/policy` (rules the system needed that the policy lacks), `/dev/secpolgenerate/errors` and `/dev/secpolgenerate/unused` (rules nothing used). Merge what is right; do not apply it blindly.
4. When `errors` stays empty through a full walkthrough run, build with `--secpol=secure`. A bad policy can leave the image unable to boot, so keep the open-mode image until the secure one has booted once.

## Restarting a process under its type (supervisor)

The supervisor runs as a non-root process of type `wfs_super_t` and starts a child with `secpollaunch wfs-tree <arguments>`. `secpollaunch` (setuid root, root only while it works) reads `secpollaunch-wfs_super_t.cfg` from `/proc/boot`, and starts the command with the type and credentials written there. The supervisor cannot choose either. This needs a small change in `qnx/supervisor/` (lane L36) and the two image lines named in the cfg file.

## Not covered

- A kernel trace (`tools/trace_mv.sh`) needs `tracelogger`, which the SDK says must be root, with the `trace` ability. Run it on an image without a policy.
- Secure boot, signed images and the other hardening topics of the System Security Guide are out of scope for the hackathon image.
