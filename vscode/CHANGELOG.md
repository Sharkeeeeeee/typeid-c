# Changelog

## [0.2.0]

- New command **Generate Multiple TypeIDs**: inserts up to 10,000 ascending IDs, one per line.
- New C snippet `typeid-fill` for `typeid_gen_fill`, added in typeid-c 0.1.5.
- Fixed: converting a selection that included quotes or surrounding spaces deleted them.
- The project links point to the typeid-c repository; the previous ones did not work.

## [0.1.0]

First release.

- Commands: Generate TypeID (inserts at every cursor), Generate TypeID and Copy to Clipboard,
  Decode TypeID, Convert TypeID to UUID, Convert UUID to TypeID.
- Hover a TypeID to see its prefix, UUID, UUID version and creation time.
- C and C++ snippets for [typeid-c](https://github.com/Sharkeeeeeee/typeid-c).
- Generated IDs are strictly ascending within a session, even within one millisecond.
- Implements TypeID spec v0.3.0 and passes all official valid and invalid test vectors.
