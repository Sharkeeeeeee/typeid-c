# TypeID Tools

Generate, decode and convert [TypeIDs](https://github.com/jetify-com/typeid) without leaving VS Code.

A TypeID is a type-safe, K-sortable, globally unique identifier built on UUIDv7, for example
`user_01h455vb4pex5vsknk084sn02q`: a lowercase type prefix, an underscore, and a 26-character
base32 suffix that encodes a UUID.

## Features

### Generate

Run **TypeID: Generate TypeID** from the Command Palette (or the editor context menu). Enter a prefix
such as `user` and a fresh TypeID is inserted at every cursor, each one different. IDs created in
one session are strictly ascending, even within the same millisecond.
**TypeID: Generate TypeID and Copy to Clipboard** puts it on the clipboard instead.

**TypeID: Generate Multiple TypeIDs** asks for a count (up to 10,000) and inserts that many IDs, one per line,
in ascending order.

### Hover

Hover over a TypeID in any file to see its prefix, UUID, UUID version and, for UUIDv7, when it was created.

### Decode and convert

- **TypeID: Decode TypeID** decodes the selection (or the TypeID under the cursor) and offers to copy the UUID.
- **TypeID: Convert TypeID to UUID** replaces each selected TypeID with its UUID.
- **TypeID: Convert UUID to TypeID** replaces each selected UUID (hyphens optional) with a TypeID using the prefix you enter.

Quotes and spaces around a selected ID are kept.

Selections that are not valid are left unchanged and reported.

### C and C++ snippets

Type `typeid-` in a C or C++ file for snippets for the single-header library
[typeid-c](https://github.com/Sharkeeeeeee/typeid-c): `typeid-new`, `typeid-parse`, `typeid-gen`,
`typeid-fill` (a batch of IDs), `typeid-tag` (a compile-time typed ID in C++), and more.

## Settings

| Setting | Default | Description |
| --- | --- | --- |
| `typeid.defaultPrefix` | `""` | Prefix suggested when generating. |
| `typeid.hover.enabled` | `true` | Show decoded details when hovering a TypeID. |

## Notes

- Hover recognizes TypeIDs that have a prefix (`user_01h4...`). A bare 26-character suffix looks
  like any other identifier, so use **Decode TypeID** on a selection for those.
- Everything runs locally; the extension makes no network requests and collects no data.
- Implements TypeID specification v0.3.0 and is tested against the official valid and invalid test vectors.

## License

Apache License 2.0. The TypeID specification and test vectors are Copyright Jetify Inc.
