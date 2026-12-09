# Any language, in shell (feature H2): read a property, then move the object. File calls only.
# usage: any_language.sh OBJECT PLACE        for example: any_language.sh shelf/upper/gear orders/1042
ROOT=${WFS_ROOT:-/world}
object=$1
place=$2
if [ -z "$object" ] || [ -z "$place" ]; then
    echo "usage: any_language.sh OBJECT PLACE" >&2
    exit 3
fi

# What is it? Every property is one line in a file.
echo "class: $(cat "$ROOT/$object/.class")"
echo "mass:  $(cat "$ROOT/$object/.mass")"

# Move it. mv is one rename; it returns when the camera has seen the object arrive.
if mv "$ROOT/$object" "$ROOT/$place/"; then
    echo "moved to $place"
else
    # A refusal is an error code, and the reason is a file.
    echo "not moved: $(cat "$ROOT/.wfs/why")"
    exit 1
fi
