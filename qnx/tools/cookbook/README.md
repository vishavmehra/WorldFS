# Cookbook

- `pack_orders.sh`: packs one order from a CSV of "order,part" lines (content.md section 10).
- `inbox_to_shelf.sh`: moves anything that lands on the inbox onto the shelf (content.md section 10).
- `heaviest_first.sh`: lists the shelf heaviest first; size is grams (content.md section 10).
- `dry_run.sh`: asks whether a move would work without moving anything (content.md section 10).
- `any_language.sh`, `any_language.py`, `any_language.c`: the same job in three languages, with only file calls: read a property, rename the object (feature H2, docs/features.md). The root comes from `WFS_ROOT`, default `/world`.
- `snapshot_compare.sh`: `tar` takes a snapshot of every object's properties and `diff -r` shows what changed between two (feature H7, docs/features.md).
