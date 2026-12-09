# From docs/content.md section 10 (cookbook comments).
# Pack one order from a CSV of "order,part" lines.
while IFS=, read -r order part; do
    # The first line is the header.
    if [ "$order" = order ]; then continue; fi
    mv "/world/shelf/$part" "/world/orders/$order/" \
        || echo "$order: $part not packed: $(cat /world/.wfs/why)"
done < orders.csv
