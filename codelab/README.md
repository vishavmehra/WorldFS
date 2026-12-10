# Mount anything

About fifteen minutes. You will serve a small world as a network folder, as a web API and as a ROS 2
message shape, check it against a stock sheet, write a world of your own in sixty lines, and pack the
tools into one tarball. No QNX and no robot are needed.

You need Python 3.10 or newer, `curl`, and a POSIX shell (Git Bash will do on Windows). Run every
command from the root of the repository. Each command below was run exactly as written, and
`tests/py/test_codelab.py` runs them again: lines that start with `$` are commands, the lines under
one are what it printed, and `...` stands for text that differs from machine to machine. A command
that ends in `&` is a server; give it a moment, then carry on in the same terminal.

**What is real here.** WorldFS makes the physical world look like a folder tree at `/world`: a place
is a folder, an object is a folder that holds a `.class` file, a property is a dot-file, and `mv` is
a physical move that the tree may refuse with an errno and a sentence. This codelab uses a
**scripted** tree that has the same shape: the places, objects, masses and the three refusals are
written by a script. Nothing in it is measured, nothing runs on QNX, and no arm moves. The bridges
are the same code that serves the real `/world`; they cannot tell the difference.

## 1. It is only files

```console
$ rm -rf build/codelab
$ python host/mount/scripted.py build/codelab/world
scripted tree (not WorldFS) written to build/codelab/world
$ ls build/codelab/world/shelf
bearing
gear
solvent
vial
$ cat build/codelab/world/shelf/gear/.class
gear
$ cat build/codelab/world/shelf/gear/.mass
0.310 kg (estimated)
```

Any program that reads files can read this. That is the point, and the rest of the codelab is about
reaching the same tree from places that are not a shell on the same machine.

## 2. Serve it over WebDAV

WebDAV is what a file manager speaks. The server listens on the loopback address only; it will not
listen on any other address unless you give it a password file (`--token-file`).

```console
$ python host/mount/davserver.py --scripted --port 8780 &
WebDAV on http://127.0.0.1:8780/  (scripted tree, not WorldFS)
$ curl -s -X PROPFIND -H 'Depth: 1' http://127.0.0.1:8780/shelf | grep -o '<D:href>[^<]*</D:href>'
<D:href>/shelf/</D:href>
<D:href>/shelf/bearing/</D:href>
<D:href>/shelf/gear/</D:href>
<D:href>/shelf/solvent/</D:href>
<D:href>/shelf/vial/</D:href>
$ curl -s http://127.0.0.1:8780/shelf/gear/.mass
0.310 kg (estimated)
```

A move is a `MOVE`, and it is one rename of the tree: here it succeeds (201), and the gear is in the
tote.

```console
$ curl -s -o /dev/null -w '%{http_code}\n' -X MOVE -H 'Destination: http://127.0.0.1:8780/orders/1042/gear' http://127.0.0.1:8780/shelf/gear
201
$ curl -s -X PROPFIND -H 'Depth: 1' http://127.0.0.1:8780/orders/1042 | grep -o '<D:href>[^<]*</D:href>'
<D:href>/orders/1042/</D:href>
<D:href>/orders/1042/gear/</D:href>
```

The scripted motor is too heavy for the arm, so the tree refuses. The errno becomes the HTTP status
(`EFBIG` is 413) and the sentence the tree wrote is the body:

```console
$ curl -s -w '%{http_code}\n' -X MOVE -H 'Destination: http://127.0.0.1:8780/shelf/motor' http://127.0.0.1:8780/bench/motor
EFBIG: motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.
413
$ curl -s http://127.0.0.1:8780/.wfs/why
motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.
```

The address `http://127.0.0.1:8780/` is what you would give a file manager (Windows "map network
drive", macOS "Connect to Server", Linux `davfs2`). None of those were tried while this codelab was
written; only `curl` was.

## 3. Serve it over REST

```console
$ python host/rest/rest_server.py --scripted --port 8781 &
REST on http://127.0.0.1:8781/v1/  (scripted tree, not WorldFS)
$ curl -s http://127.0.0.1:8781/v1/world/shelf | grep -o '"name":"[a-z]*"'
"name":"bearing"
"name":"gear"
"name":"solvent"
"name":"vial"
$ curl -s http://127.0.0.1:8781/v1/world/shelf/vial/.class
{"path":"shelf/vial/.class","kind":"property","size":5,"encoding":"utf-8","text":"vial\n"}
$ curl -s -w '%{http_code}\n' -X POST -H 'Content-Type: application/json' -d '{"from":"shelf/vial","to":"orders/1042/vial"}' http://127.0.0.1:8781/v1/move
{"moved":{"from":"shelf/vial","to":"orders/1042/vial"}}
200
$ curl -s -w '%{http_code}\n' -X POST -H 'Content-Type: application/json' -d '{"from":"shelf/solvent","to":"orders/1042/solvent"}' http://127.0.0.1:8781/v1/move
{"errno":"EACCES","why":"solvent belongs to stock:supervisor with mode 0770. You are ..."}
403
```

The request body is exactly `{"from": ..., "to": ...}`; anything else is refused with 400 before
anything is touched.

## 4. Mount anything: five methods

`host/mount/world_backend.py` describes the whole interface a bridge needs: `stat`, `listdir`,
`read`, `move` and `why`. `codelab/greenhouse.py` implements those five over a Python dictionary, so
that plants are objects, two greenhouse areas are places, and a plant that cannot stand the cold is
refused with a sentence. Open it; it is about a hundred lines, and none of them know about HTTP.

```console
$ python codelab/greenhouse.py --bridge rest --port 8783 &
greenhouse (rest) on http://127.0.0.1:8783/
$ curl -s http://127.0.0.1:8783/v1/world/bench | grep -o '"name":"[a-z.]*"'
"name":".temp"
"name":"basil"
"name":"orchid"
$ curl -s -w '%{http_code}\n' -X POST -H 'Content-Type: application/json' -d '{"from":"bench/orchid","to":"cold-frame/orchid"}' http://127.0.0.1:8783/v1/move
{"errno":"ERANGE","why":"orchid needs 15 C or more; cold-frame is 4 C."}
422
$ curl -s -w '%{http_code}\n' -X POST -H 'Content-Type: application/json' -d '{"from":"cold-frame/kale","to":"bench/kale"}' http://127.0.0.1:8783/v1/move
{"moved":{"from":"cold-frame/kale","to":"bench/kale"}}
200
```

The same world can be given to the WebDAV bridge instead, with one word changed:

```console
$ python codelab/greenhouse.py --bridge dav --port 8782 &
greenhouse (dav) on http://127.0.0.1:8782/
$ curl -s -X PROPFIND -H 'Depth: 1' http://127.0.0.1:8782/cold-frame | grep -o '<D:href>[^<]*</D:href>'
<D:href>/cold-frame/</D:href>
<D:href>/cold-frame/.temp</D:href>
<D:href>/cold-frame/kale/</D:href>
```

To mount something of your own, copy `greenhouse.py`, replace the dictionary with whatever you have
(a database, a sensor, a cloud bucket), and keep the five methods honest: raise
`WorldError("ERANGE", "the sentence")` for a refusal, and the bridges turn it into a status code, a
body and an entry in `why`.

## 5. Check the shelves against a sheet

`wfs reconcile` compares the world with a stock sheet. It reads the tree with the same `wfs`
helper as `wfs inventory`, and writes nothing. Point it at the tree of step 1, which no bridge has
touched:

```console
$ cat codelab/stock.csv
place,class,count
shelf,gear,1
shelf,bearing,1
shelf,vial,1
shelf,solvent,1
bench,apple,1
bench,motor,1
$ WFS_ROOT=build/codelab/world WFS_BIN=qnx/tools/wfs sh qnx/tools/wfs-reconcile codelab/stock.csv; echo "status $?"
reconcile: the world matches the sheet (6 stock lines)
status 0
```

Now move something with plain `mv`, the way the real tree is used, and look again:

```console
$ mv build/codelab/world/shelf/gear build/codelab/world/orders/1042/
$ WFS_ROOT=build/codelab/world WFS_BIN=qnx/tools/wfs sh qnx/tools/wfs-reconcile codelab/stock.csv; echo "status $?"
extra       orders/1042/gear  ...
missing     shelf/gear  ...
reconcile: 2 differences ...
status 1
```

Exit status 0 means they agree and 1 means they differ. (On the QNX machine this is
`wfs reconcile <sheet>`; the dispatch line that makes `wfs` call it is listed in the lane report and
not yet in `qnx/tools/wfs`.)

## 6. The ROS 2 message shape

The ROS 2 node (`host/ros2/wfs_node.py`) has not been run: no ROS 2 is installed where this was
written. Everything it decides is in `host/ros2/translate.py`, which takes text and gives text, so
the messages can be tried without ROS:

```console
$ python -c "import sys; sys.path[:0] = ['host/mount', 'host/ros2']; import scripted, translate; w, done = scripted.open_scripted(); print(translate.move_result(w, '{\"from\":\"shelf/vial\",\"to\":\"orders/1042/vial\"}')); print(translate.move_result(w, '{\"from\":\"bench/motor\",\"to\":\"shelf/motor\"}')); print(translate.inventory(w)[:62]); done()"
{"ok":true,"from":"shelf/vial","to":"orders/1042/vial"}
{"ok":false,"from":"bench/motor","to":"shelf/motor","errno":"EFBIG","why":"motor is about ..."}
{"v":1,"objects":[{"path":"bench/apple","class":"apple"},{"pat
```

A node would publish the first two lines on `/wfs/move_result` and the third on `/wfs/inventory`.

## 7. Pack it

`tools/package.sh` stages built binaries, shell tools and data into a tarball under `build/`, which
git ignores. There are no QNX binaries on this machine, so the package holds the scripts, the data
and (with `--with-host`) the bridges; it says which of the nine processes are missing.

```console
$ sh tools/package.sh --with-host --version codelab --out build/codelab
package: WARNING no binary for: wfs-armdrv wfs-safety wfs-ctrl wfs-scene wfs-eyes wfs-referee wfs-plan wfs-tree wfs-ask (looked in ...)
package: build them with: sh tools/mkimage.sh --arch x86_64
package: ... (... files, 0 of 9 processes, arch x86_64)
... *build/codelab/wfs-codelab-x86_64.tar.gz
$ tar -tzf build/codelab/wfs-codelab-x86_64.tar.gz | grep -c '/bin/wfs'
4
```

A Raspberry Pi 5 image needs the Pi 5 board support package, which is not installed here, so the
recipe in `tools/package.sh` has not been run:

```console
$ sh tools/package.sh pi-image; echo "status $?"
pi-image: not built. No Raspberry Pi 5 BSP was found (looked in $QNX_PI_BSP,
pi-image: ~/qnx800/bsp and $QNX_TARGET/aarch64le/boot/sys for *rpi*, *raspberry*,
pi-image: *bcm2712*). Install it from the QNX Software Center, signed in, then follow
pi-image: the recipe at the top of tools/package.sh; it has not been run.
status 3
```

## Where next

The bridges here reach a world on the same machine, or on one you can already see over the network.
`qnx/hive/` holds the pieces of a third way, encrypted worlds of other machines at
`/net/<machine>/world`: framing, a pre-shared-key handshake and encrypted records, tested against the
RFC vectors. The glue that plugs them into the network stack is not written, and none of it has run
on QNX.
