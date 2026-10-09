"""Summarize the object tree recorded by `mtp-send scan --log ...` JSONL output."""
import argparse, json
from pathlib import Path


def load(paths):
    objects = {}
    for path in paths:
        for line in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
            line = line.strip()
            if not line.startswith("{"):
                continue
            try:
                event = json.loads(line)
            except json.JSONDecodeError:
                continue
            if event.get("event") == "object":
                objects[event["object"]["id"]] = event["object"]
    return objects


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("logs", nargs="*", default=["tools/mtp-sender/scan-folder.jsonl", "tools/mtp-sender/scan-file.jsonl"])
    parser.add_argument("--name", default="", help="only print paths containing this text")
    parser.add_argument("--top", action="store_true", help="print direct children of every unknown parent")
    parser.add_argument("--stats", action="store_true", help="print handle statistics")
    args = parser.parse_args()

    objects = load(args.logs)
    paths = {}

    if args.stats:
        handles = sorted(int(oid[1:], 16) for oid in objects if oid[:1] == "o")
        if not handles:
            print("no handles")
            return
        print(f"count {len(handles)}")
        print(f"min {hex(handles[0])}  max {hex(handles[-1])}")
        prefixes = {}
        for handle in handles:
            prefixes[handle >> 24] = prefixes.get(handle >> 24, 0)+1
        print("prefixes " + ", ".join(f"0x{key:X}000000:{value}" for key, value in sorted(prefixes.items())))
        gaps = [(handles[i], handles[i+1]) for i in range(len(handles)-1) if handles[i+1]-handles[i] > 1]
        print(f"gaps {len(gaps)}")
        for low, high in gaps[:12]:
            print(f"  {hex(low)} -> {hex(high)}")
        return

    def path_of(oid):
        if oid in paths:
            return paths[oid]
        chain, seen, current = [], set(), oid
        while current and current in objects and current not in seen:
            seen.add(current)
            o = objects[current]
            chain.append(o.get("filename") or o.get("name") or current)
            current = o.get("parent") or ""
        value = "\\".join(reversed(chain)) if chain else oid
        paths[oid] = value
        return value

    if args.top:
        known = set(objects)
        roots = {}
        for o in objects.values():
            parent = o.get("parent") or ""
            if parent and parent not in known:
                roots.setdefault(parent, []).append(o)
        for parent, children in sorted(roots.items()):
            print(f"{parent}: {len(children)} entries")
            for o in sorted(children, key=lambda x: x.get("name") or ""):
                print(f"  {o.get('filename') or o.get('name')}  ({o['id']})")
        return

    for oid in sorted(objects, key=path_of):
        path = path_of(oid)
        if args.name and args.name.lower() not in path.lower():
            continue
        folder = "D" if (objects[oid].get("content_type") or "").upper().startswith("{27E2E392") else "F"
        size = f"  {objects[oid]['size']} bytes" if objects[oid].get("size") else ""
        print(f"[{folder}] {path}{size}  ({oid})")


if __name__ == "__main__":
    main()
