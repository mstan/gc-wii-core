# SPDX-License-Identifier: MIT
"""Select the renderer's recipe contract without reading title recipe rows."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path


def select(render_pipeline: str, gpu_frame_packets: bool) -> dict:
    if render_pipeline not in ("retail", "packet") or type(gpu_frame_packets) is not bool:
        raise ValueError("Unknown renderer recipe ABI selection")
    root = Path(__file__).resolve().parent
    names = ("recipe_abi.json", "recipe_abi_variants.json", "recipe_abi.py")
    sources = {name: (root / name).read_bytes() for name in names}
    abi = json.loads(sources["recipe_abi.json"])
    variants = json.loads(sources["recipe_abi_variants.json"])
    if (variants.get("format") != "gcnllr.renderer-recipe-variants" or variants.get("version") != 1 or
            abi.get("format") != "gcnllr.renderer-recipe-abi" or abi.get("version") != 1 or
            abi.get("schema") != 1 or abi.get("endianness") != "little" or
            [row["type"] for row in abi["types"]] != list(range(4))):
        raise ValueError("Unsupported renderer recipe ABI metadata")
    variant = "retail-frame-packets" if render_pipeline == "retail" and gpu_frame_packets else render_pipeline
    for kind, replacement in variants["variants"][variant].items():
        kind = int(kind)
        if kind not in range(4) or set(replacement) != {"config_version", "config_size"}:
            raise ValueError("Invalid renderer recipe ABI override")
        abi["types"][kind].update(replacement)
    abi["variant"] = variant
    abi["source_sha256"] = {"native/gx/" + name: hashlib.sha256(data).hexdigest()
                            for name, data in sources.items()}
    return abi


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--render-pipeline", choices=("retail", "packet"), required=True)
    parser.add_argument("--gpu-frame-packets", choices=("ON", "OFF"), required=True)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    document = json.dumps(select(args.render_pipeline, args.gpu_frame_packets == "ON"), indent=2) + "\n"
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        # Keep configure incremental when only unrelated inputs change.
        if not args.output.is_file() or args.output.read_bytes() != document.encode("utf-8"):
            args.output.write_text(document, encoding="utf-8", newline="\n")
    else:
        print(document, end="")


if __name__ == "__main__":
    main()
