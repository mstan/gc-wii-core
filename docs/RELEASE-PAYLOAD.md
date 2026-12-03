# Release payload policy

The shared `tools/release_policy.py` validates a staged player package before
it is archived. Call `payload(stage)` and retain the returned member hashes.
For ZIP output, call `verify_zip(archive, stage, hashes)` afterward. The
separate `default_source()` check only validates source history/cleanliness;
importing that function does not inspect the payload.

The allow-list admits these classes:

| Class | Validation |
|---|---|
| Host programs/libraries | Approved native file names with PE, ELF or Mach-O headers |
| Runtime text/configuration and notices | Supported text types, valid encoding and no machine paths |
| UI pictures, fonts and shaders | Supported types and format headers; shared UI image naming is retained |
| Bundled Python library | The application-local standard-library ZIP, containing Python bytecode only |
| Corresponding source | Source archives under `source/`, recursively checked against source/text/asset types |

Everything else is refused. Original disc, firmware, NAND, ticket, module and
save formats are outside these classes, including raw binary blobs. User
configuration, save/private directories and links are also refused.

Every text member is checked for absolute drive paths and user-home paths.
Native programs and other binary members are checked for UTF-8/ASCII and
UTF-16 path strings. Binary string boundaries distinguish actual path text
from coincidental glyph or opcode bytes. Archive contents are inspected after
decompression; compressed bytes are not treated as strings. Archive traversal,
duplicate names, links, encryption and excessive nesting are refused.

Hashing, string scanning and ZIP verification stream bounded chunks rather
than loading an entire executable or package into memory. A failed check
reports the offending member and does not silently rewrite the payload.
