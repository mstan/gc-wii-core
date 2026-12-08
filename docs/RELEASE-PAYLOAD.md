# Release payload policy

The shared `tools/release_policy.py` validates a staged player package before
it is archived. Construct `local_paths(source_roots=..., build_roots=...)`
with every selected source checkout and build/cache/output directory. Pass
that context to `payload(stage, path_policy=paths)` and retain its member hashes.
For ZIP output, call `verify_zip(archive, stage, hashes, path_policy=paths)` afterward. The
separate `default_source()` check only validates source history/cleanliness;
importing that function does not inspect the payload.

The allow-list admits these classes:

| Class | Validation |
|---|---|
| Host programs/libraries | Approved native file names with PE, ELF or Mach-O headers |
| Runtime text/configuration and notices | Supported text types, valid encoding and no machine paths |
| UI pictures, fonts and shaders | Supported types and format headers; shared UI image naming is retained |
| Bundled pipeline cache | `initial_pipeline_cache.db` with a SQLite header, holding exactly Aurora's schema-1 `aurora_schema`/`pipeline_cache` tables and indexes, with every configuration blob matching its declared size (at most 64 MiB) |
| Bundled Python library | Application-local standard-library ZIP: bytecode plus explicitly named grammar/documentation resources |
| Corresponding source | Source archives under `source/`, recursively checked against source/text/asset types |

Everything else is refused. Original disc, firmware, NAND, ticket, module and
save formats are outside these classes, including raw binary blobs. User
configuration, save/private directories and links are also refused.

Every member is checked for the specified local roots, the current user's
home/temp directories and the user name as a path component. Matching is
case-insensitive, accepts either slash style and escaped separators, and scans
UTF-8/ASCII plus aligned or unaligned UTF-16. The package's own text files
also reject generic absolute drive/home paths. Third-party library constants,
Python bytecode, source archives and notices are scanned for local roots;
an unrelated upstream path or documentation example is not a local leak.
No dependency hash exemption or binary modification is needed.
Archive contents are inspected after
decompression; compressed bytes are not treated as strings. Archive traversal,
duplicate names, links, encryption and excessive nesting are refused.

Hashing, string scanning and ZIP verification stream bounded chunks rather
than loading an entire executable or package into memory. A failed check
reports the offending member and does not silently rewrite the payload.
