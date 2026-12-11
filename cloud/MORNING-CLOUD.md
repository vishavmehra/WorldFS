# Cloud mirror: morning steps (run only after you approve; nothing has been created yet)

Creates 2 things in project `omnicult-app`: database `worldfs` and Hosting site `worldfs-qnx`. Touches nothing else.
Run from the repo root. Each step lists what it creates and how to undo it.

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
5. `set WFS_CLOUD_WEB_ENV=D:/Development/AI ML/Kalam/.env.local` then `node host/cloud/build_web.mjs`
   Writes `cloud/build/` (git-ignored, holds the web config). Undo: delete `cloud/build/`.
6. `cd cloud && firebase deploy --project omnicult-app --non-interactive --only "firestore:worldfs,hosting:worldfs-qnx"`
   Puts `firestore.rules` on `worldfs` and the page on `worldfs-qnx`. Undo: the step 3 and step 4 undos remove both.
7. Authorized domains (your Console action, an Auth setting I do not touch): Firebase Console, Authentication, Settings,
   Authorized domains, Add domain: `worldfs-qnx.web.app` and `worldfs-qnx.firebaseapp.com`. Undo: remove the two rows.
8. Open https://worldfs-qnx.web.app, sign in with Google, copy the uid it shows, then
   `node host/cloud/viewers.mjs add <uid>`. Reload. Undo: `node host/cloud/viewers.mjs remove <uid>`.
9. `node host/cloud/mirror.mjs --dry-run` to see what would be sent, then `node host/cloud/mirror.mjs`. Stop it with Ctrl+C.
   It writes `worlds/warehouse/state/latest`, `worlds/warehouse/frame/latest` and a ring of 500 `worlds/warehouse/events/NNN` in `worldfs`.
   Camera frames go only while the bridge state says `frame.source` is `simulated`; otherwise none leave the machine.
   Undo: stop the mirror; step 3 undo removes all of the data.

Optional, not needed to deploy: `make cloud-emu-test` rehearses the rules and mirror on a local emulator. It needs Java 21; set `WFS_EMU_JAVA`
to that `java` executable (no default is assumed).

Not done by me and not needed tonight: App Check, billing, the existing `kalam` database and the other sites and buckets.
