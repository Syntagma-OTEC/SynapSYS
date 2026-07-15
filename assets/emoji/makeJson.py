import os
import json

cwd = os.getcwd()
output = []

desired_order = ["people", "objects", "symbols"]

for entry in sorted(os.listdir(cwd)):
    dir_path = os.path.join(cwd, entry)
    if not os.path.isdir(dir_path):
        continue
    if entry.lower() == "review":
        continue

    emojis = []

    for filename in sorted(os.listdir(dir_path)):
        if not filename.lower().endswith(".svg"):
            continue

        shortcode = f":{os.path.splitext(filename)[0]}:"
        rel_path = os.path.join(entry, filename)

        emojis.append({
            "shortcode": shortcode,
            "path": rel_path
        })

    output.append({
        "cName": entry,
        "cSvgIconPath": "",  # define manually
        "emojis": emojis
    })

# Sort output based on desired_order
output.sort(
    key=lambda x: desired_order.index(x["cName"].lower())
    if x["cName"].lower() in desired_order else len(desired_order)
)

with open("emojis.json", "w", encoding="utf-8") as f:
    json.dump(output, f, indent=2, ensure_ascii=False)
