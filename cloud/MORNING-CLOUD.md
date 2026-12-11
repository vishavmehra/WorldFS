# Cloud mirror and public page: morning steps (run only after you approve; nothing has been created yet)

Creates 2 things in project `omnicult-app`: database `worldfs` and Hosting site `worldfs-qnx`. Touches nothing else.
Run from the repo root. Each step lists what it creates and how to undo it.

The page is PUBLIC and read only (decision D-101, 2026-12-11): there is no sign-in, no allowlist and no Auth setting to change.
Anyone with the link reads three things from `worldfs`: `worlds/warehouse/state/latest`, `worlds/warehouse/frame/latest` and the
event ring `worlds/warehouse/events/NNN` (a list only as a page of 50 or fewer). Nobody can write from a browser. The mirror writes with
its own service account, which is not subject to the rules. Everything else in the database is closed.

1. Dedicated key (you, in the Cloud Console; the mirror refuses a `firebase-adminsdk-*` key).
   Create service account `worldfs-mirror`, grant `Cloud Datastore User` with an IAM condition limiting it to the
   `worldfs` database (`resource.name == "projects/omnicult-app/databases/worldfs"`; check the condition editor accepts it).
   Make a JSON key and keep it OUT of Downloads and synced folders (OneDrive, Dropbox, Drive), for example
   `C:\Users\<you>\.worldfs\mirror-key.json`. `set WFS_CLOUD_SA_FILE=` that path. Undo: delete the key, then the account.
2. `firebase login` as yourself (deploys use your login, never the mirror key).
3. `firebase firestore:databases:create worldfs --location asia-south1 --delete-protection ENABLED --project omnicult-app`
   Creates database `worldfs`. Undo: `firebase firestore:databases:update worldfs --delete-protection DISABLED --project omnicult-app`
   then `firebase firestore:databases:delete worldfs --project omnicult-app`.
4. `firebase hosting:sites:create worldfs-qnx --project omnicult-app`
   Creates site `worldfs-qnx` (https://worldfs-qnx.web.app). Undo: `cd cloud && firebase hosting:sites:delete worldfs-qnx --project omnicult-app`.
5. The recorded run that ships with the page. `host/cloud/web/recorded/` holds a first capture taken from a real QNX guest
   that was stopped, with no objects in `/world` (it is not a good one to show). Before deploying, bring up a healthy run
   (the host plant, the QNX guest with `wfs-export`, and `python host/dashboard/bridge.py --qnx 127.0.0.1:<port>`), let the scene
   settle, then `node host/cloud/capture_recorded.mjs --port <bridge port>`. It refuses a bridge that is not connected to QNX or
   a host-only scene, and it writes `recorded/state.json` and `recorded/frame.jpg` with a "Recorded <date>, QEMU on a laptop" label.
   Look at the page locally first: `node host/cloud/serve_local.mjs` (see its header). Undo: `git checkout host/cloud/web/recorded`.
6. `set WFS_CLOUD_WEB_ENV=D:/Development/AI ML/Kalam/.env.local` then `node host/cloud/build_web.mjs`
   Writes `cloud/build/` (git-ignored, holds the web config): `index.html` (the landing page), `live.html` (the dashboard), the
   recorded run, and `firebase-config.js`. The page uses only the web API key and project id from that file; it loads the Firebase
   SDK for Firestore from gstatic and nothing for sign-in. Undo: delete `cloud/build/`.
7. `cd cloud && firebase deploy --project omnicult-app --non-interactive --only "firestore:worldfs,hosting:worldfs-qnx"`
   Puts `firestore.rules` on `worldfs` and the page on `worldfs-qnx`. Undo: the step 3 and step 4 undos remove both.
8. `node host/cloud/mirror.mjs --dry-run` to see what would be sent, then `node host/cloud/mirror.mjs`. Stop it with Ctrl+C.
   It writes `worlds/warehouse/state/latest`, `worlds/warehouse/frame/latest` and a ring of 500 `worlds/warehouse/events/NNN` in `worldfs`.
   Camera frames go only while the bridge state says `frame.source` is `simulated`; otherwise none leave the machine.
   Undo: stop the mirror; step 3 undo removes all of the data.
9. Open https://worldfs-qnx.web.app. While the mirror runs the live view says "live: QNX 8.0 in QEMU". With the mirror stopped,
   within about a minute it switches to the recorded run and says so ("Recorded <date>, QEMU on a laptop").

Optional, not needed to deploy: `make cloud-emu-test` rehearses the rules and mirror on a local emulator. It needs Java 21; set `WFS_EMU_JAVA`
to that `java` executable (no default is assumed). `make cloud-page-test` rehearses the page in headless Chrome with no Java and no network.

Because the page is public, anyone with the link can read the three documents above, and each read counts against the Firestore quota.
Not done by me and not needed tonight: App Check (would limit reads to the page itself), billing alerts, the existing `kalam`
database and the other sites and buckets. `host/cloud/viewers.mjs` belongs to the earlier signed-in design and is no longer used by the rules.
