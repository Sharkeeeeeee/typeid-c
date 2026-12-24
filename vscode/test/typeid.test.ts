import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";
import {
    Generator, TYPEID_IN_TEXT, TypeIdError, decode, formatTypeId, parseTypeId, parseUuid, timestampMs, unwrap, uuidToString,
} from "../src/typeid";

// Compiled to vscode/out/test; the vectors are shared with the C library.
const spec = join(__dirname, "..", "..", "..", "tests", "spec");
const read = (file: string) => JSON.parse(readFileSync(join(spec, file), "utf8"));
const ID = "user_01h455vb4pex5vsknk084sn02q";
const UUID = "01890a5d-ac96-774b-bcce-b302099a8057";

test("official valid vectors", () => {
    const vectors = read("valid.json");
    assert.ok(vectors.length > 0);
    for (const v of vectors) {
        const id = parseTypeId(v.typeid);
        assert.equal(id.prefix, v.prefix, v.name);
        assert.equal(uuidToString(id.uuid), v.uuid, v.name);
        assert.equal(formatTypeId({ prefix: v.prefix, uuid: parseUuid(v.uuid) }), v.typeid, v.name);
    }
});

test("official invalid vectors", () => {
    const vectors = read("invalid.json");
    assert.ok(vectors.length > 0);
    for (const v of vectors) {
        assert.throws(() => parseTypeId(v.typeid), TypeIdError, v.name);
    }
});

test("decode", () => {
    const d = decode(ID);
    assert.deepEqual([d.prefix, d.uuid, d.uuidVersion, d.date?.getTime()], ["user", UUID, 7, 1688096058518]);
    assert.equal(decode(formatTypeId({ prefix: "", uuid: parseUuid("f47ac10b-58cc-4372-a567-0e02b2c3d479") })).date, undefined);
});

test("generator is strictly ascending through a fixed clock, exhaustion and rollback", () => {
    let now = 1_700_000_000_000;
    const gen = new Generator(() => now);
    let prev = "";
    for (let i = 0; i < 12_000; i++) {
        if (i === 6_000) now -= 5_000;
        const id = gen.next("evt");
        assert.equal(id.uuid[6] >> 4, 7);
        assert.equal(id.uuid[8] >> 6, 2);
        const text = formatTypeId(id);
        assert.ok(text > prev, `#${i}`);
        prev = text;
    }
    assert.ok(timestampMs(parseTypeId(prev).uuid) - 1_700_000_000_000 <= 3);
    assert.throws(() => gen.next("Bad"), TypeIdError);
});

test("unwrap keeps everything around the ID", () => {
    for (const [before, after] of [["", ""], ['"', '"'], ["  '", "' \n"], ["`", "`"], ['" ', ' "']]) {
        assert.deepEqual(unwrap(before + ID + after), { before, core: ID, after });
    }
    assert.deepEqual(unwrap('""'), { before: '""', core: "", after: "" });
});

test("finds TypeIDs in text", () => {
    const find = (s: string) => [...s.matchAll(TYPEID_IN_TEXT)].map((m) => m[0]);
    assert.deepEqual(find(`{"id":"${ID}", x=${ID}}`), [ID, ID]);
    assert.deepEqual(find(`X${ID} ${ID}0 user_81h455vb4pex5vsknk084sn02`), []);
});
