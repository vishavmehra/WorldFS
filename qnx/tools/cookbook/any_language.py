# Any language, in Python (feature H2): read a property, then move the object. File calls only:
# os.stat, open and read, os.rename.
# usage: python3 any_language.py OBJECT PLACE    for example: ... shelf/upper/gear orders/1042
import os
import stat
import sys

root = os.environ.get("WFS_ROOT", "/world")
if len(sys.argv) != 3:
    sys.exit("usage: any_language.py OBJECT PLACE")
obj, place = sys.argv[1], sys.argv[2]
src = os.path.join(root, obj)
try:
    is_object = stat.S_ISDIR(os.stat(src).st_mode)     # an object is a directory
except OSError as e:
    sys.exit(f"{obj}: {e.strerror}")
if not is_object:
    sys.exit(f"{obj} is not an object")


def prop(name):                                    # every property is one line in a file
    with open(os.path.join(src, name)) as f:
        return f.read().strip()


print("class:", prop(".class"))
print("mass: ", prop(".mass"))

# rename does not move "into" a place the way mv does, so name the whole new path.
try:
    os.rename(src, os.path.join(root, place, os.path.basename(obj)))
except OSError as e:
    with open(os.path.join(root, ".wfs", "why")) as f:       # an error code, and the reason is a file
        sys.exit(f"not moved: {e.strerror}: {f.read().strip()}")
print("moved to", place)
