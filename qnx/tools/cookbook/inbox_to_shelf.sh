# From docs/content.md section 10 (cookbook comments).
# Put anything that lands on the inbox onto the shelf.
tail -f /world/.wfs/events | while read -r _ kind subject _; do
    case "$kind $subject" in
        "appear inbox/"*) mv "/world/$subject" /world/shelf/ ;;
    esac
done
