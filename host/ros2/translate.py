"""The translation layer of the ROS 2 bridge (P1-26): text in, text out, no rclpy.

wfs_node.py is a thin wrapper that hands the strings of std_msgs/String messages to these functions
and publishes what they return. Everything that decides anything lives here, so it is tested without
ROS 2 installed (tests/py/test_ros2_translate.py).

Topics (std_msgs/String, the data field is one JSON object, at most MSG_MAX bytes):

  /wfs/move         in    {"from": "shelf/gear", "to": "orders/1042/gear"}
  /wfs/move_result  out   {"ok": true,  "from": ..., "to": ...}
                          {"ok": false, "from": ..., "to": ..., "errno": "EFBIG", "why": "<sentence>"}
  /wfs/inventory    out   {"v": 1, "objects": [{"path": "shelf/gear", "class": "gear"}, ...],
                           "truncated": false}      every INVENTORY_PERIOD_S seconds

A move is the same one rename of the world as the WebDAV mount and the REST service make, through the
same five-method interface (host/mount/world_backend.World). A message that is not exactly the two
strings is answered {"ok": false, "errno": "EINVAL"}; nothing is moved for it. Paths are checked by
split_path before any file is touched.

Standard library only.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "mount"))
from world_backend import (MAX_DEPTH, WorldError, clean_why, split_path)    # noqa: E402

TOPIC_MOVE = "/wfs/move"
TOPIC_MOVE_RESULT = "/wfs/move_result"
TOPIC_INVENTORY = "/wfs/inventory"
MSG_MAX = 4096                   # bytes of one incoming message
INVENTORY_MAX = 500              # objects in one inventory message
INVENTORY_PERIOD_S = 5.0
API = 1


def dumps(obj):
    return json.dumps(obj, separators=(",", ":"))


def parse_move(text):
    """(from, to) from a /wfs/move message; WorldError EINVAL if it is anything but the two strings."""
    if not isinstance(text, str) or len(text.encode("utf-8", "replace")) > MSG_MAX:
        raise WorldError("EINVAL", "the message is too large")
    try:
        req = json.loads(text)
    except (ValueError, RecursionError):
        raise WorldError("EINVAL", "the message is not JSON") from None
    if (not isinstance(req, dict) or set(req) != {"from", "to"}
            or not all(isinstance(v, str) for v in req.values())):
        raise WorldError("EINVAL", 'the message is {"from": ..., "to": ...}')
    split_path(req["from"])
    split_path(req["to"])
    return req["from"], req["to"]


def move_result(world, text, read_only=False):
    """Handle one /wfs/move message and return the /wfs/move_result message for it."""
    src = dst = ""
    try:
        src, dst = parse_move(text)
        if read_only:
            raise WorldError("EROFS", "This bridge was started read-only. Nothing moves through it.")
        world.move(src, dst)
    except WorldError as e:
        name = "".join(c for c in e.name if c.isalnum() or c == "_")[:24] or "EIO"
        return dumps({"ok": False, "from": src, "to": dst, "errno": name, "why": clean_why(e.why)})
    return dumps({"ok": True, "from": src, "to": dst})


def _class_of(world, path):
    try:
        return clean_why(world.read(path + "/.class", 64).decode("utf-8", "replace")) or "unknown"
    except WorldError:
        return "unknown"


def inventory(world):
    """The /wfs/inventory message: every object in the tree and its class, in name order."""
    found, state = [], {"truncated": False}

    def walk(path, depth):
        if depth > MAX_DEPTH or state["truncated"]:
            return
        for e in world.listdir(path):
            if e.name.startswith("."):               # .wfs and the properties are not things
                continue
            child = f"{path}/{e.name}" if path else e.name
            if e.kind == "object":
                if len(found) >= INVENTORY_MAX:
                    state["truncated"] = True
                    return
                found.append({"path": child, "class": _class_of(world, child)})
            if e.is_dir:
                walk(child, depth + 1)

    try:
        walk("", 0)
    except WorldError:
        state["truncated"] = True                     # a listing that failed is a partial inventory
    return dumps({"v": API, "objects": found, "truncated": state["truncated"]})
