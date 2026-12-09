# From docs/content.md section 10 (cookbook comments).
# Would it work? Ask without moving anything. The plan file takes one command line, "mv <src> <dst>"
# or "rm <path>", paths relative to /world (filesystem-spec 6), and answers with its verdict.
echo "mv shelf/upper/gear orders/1042" > /world/.wfs/plan && cat /world/.wfs/plan
