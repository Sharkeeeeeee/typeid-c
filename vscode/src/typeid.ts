/**
 * TypeID (spec v0.3.0) codec and UUIDv7 generator. Pure TypeScript with no
 * dependency on the `vscode` module, so it can be unit tested with plain Node.
 * https://github.com/jetify-com/typeid/tree/main/spec
 */
import { randomBytes } from "node:crypto";

export const PREFIX_MAX = 63;
export const SUFFIX_LEN = 26;

const ALPHABET = "0123456789abcdefghjkmnpqrstvwxyz";
const PREFIX_RE = /^([a-z]([a-z_]{0,61}[a-z])?)?$/;

export type TypeIdErrorCode = "invalid_prefix" | "invalid_suffix" | "overflow" | "invalid_uuid";

export class TypeIdError extends Error {
    constructor(readonly code: TypeIdErrorCode, message: string) {
        super(message);
        this.name = "TypeIdError";
    }
}

export interface TypeId {
    prefix: string;
    /** 16 big-endian UUID bytes. */
    uuid: Uint8Array;
}

export interface Decoded {
    prefix: string;
    suffix: string;
    uuid: string;
    uuidVersion: number;
    /** Creation time; only UUIDv7 carries one. */
    date: Date | undefined;
}

export function isValidPrefix(prefix: string): boolean {
    return prefix.length <= PREFIX_MAX && PREFIX_RE.test(prefix);
}

function requireValidPrefix(prefix: string): void {
    if (!isValidPrefix(prefix)) {
        throw new TypeIdError(
            "invalid_prefix",
            `Invalid prefix "${prefix}": use at most ${PREFIX_MAX} lowercase letters or underscores, starting and ending with a letter.`,
        );
    }
}

/** Encodes 16 UUID bytes as the 26-character base32 suffix. */
export function encodeSuffix(uuid: Uint8Array): string {
    if (uuid.length !== 16) {
        throw new TypeIdError("invalid_uuid", "A UUID must be exactly 16 bytes.");
    }
    let n = 0n;
    for (const b of uuid) {
        n = (n << 8n) | BigInt(b);
    }
    // 26 characters carry 130 bits; the first one only has 3 meaningful bits.
    let out = "";
    for (let i = 0; i < SUFFIX_LEN; i++) {
        out = ALPHABET[Number(n & 31n)] + out;
        n >>= 5n;
    }
    return out;
}

/** Decodes a 26-character base32 suffix into 16 UUID bytes. */
export function decodeSuffix(suffix: string): Uint8Array {
    if (suffix.length !== SUFFIX_LEN) {
        throw new TypeIdError("invalid_suffix", `The suffix must be ${SUFFIX_LEN} characters, got ${suffix.length}.`);
    }
    let n = 0n;
    for (const ch of suffix) {
        const v = ALPHABET.indexOf(ch);
        if (v < 0) {
            throw new TypeIdError("invalid_suffix", `The suffix has an invalid character "${ch}". Allowed: ${ALPHABET}.`);
        }
        n = (n << 5n) | BigInt(v);
    }
    if (suffix[0] > "7") {
        throw new TypeIdError("overflow", "The suffix encodes more than 128 bits (its first character must be 7 or lower).");
    }
    const out = new Uint8Array(16);
    for (let i = 15; i >= 0; i--) {
        out[i] = Number(n & 0xffn);
        n >>= 8n;
    }
    return out;
}

export function parseTypeId(text: string): TypeId {
    // The separator is the last underscore; the suffix never contains one.
    const sep = text.lastIndexOf("_");
    if (sep === -1) {
        return { prefix: "", uuid: decodeSuffix(text) };
    }
    const prefix = text.slice(0, sep);
    if (prefix.length === 0) {
        throw new TypeIdError("invalid_prefix", "A TypeID with an underscore needs a non-empty prefix.");
    }
    requireValidPrefix(prefix);
    return { prefix, uuid: decodeSuffix(text.slice(sep + 1)) };
}

export function formatTypeId(id: TypeId): string {
    requireValidPrefix(id.prefix);
    const suffix = encodeSuffix(id.uuid);
    return id.prefix ? `${id.prefix}_${suffix}` : suffix;
}

export function uuidToString(uuid: Uint8Array): string {
    const hex = Buffer.from(uuid).toString("hex");
    return `${hex.slice(0, 8)}-${hex.slice(8, 12)}-${hex.slice(12, 16)}-${hex.slice(16, 20)}-${hex.slice(20)}`;
}

/** Parses a UUID with or without hyphens, in any case. */
export function parseUuid(text: string): Uint8Array {
    const t = text.trim();
    const hyphenated = /^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$/.test(t);
    if (!hyphenated && !/^[0-9a-fA-F]{32}$/.test(t)) {
        throw new TypeIdError("invalid_uuid", "Not a UUID: expected 32 hex digits, optionally grouped as 8-4-4-4-12.");
    }
    return new Uint8Array(Buffer.from(t.replace(/-/g, ""), "hex"));
}

/** Unix time in milliseconds stored in the first 48 bits (meaningful for UUIDv7). */
export function timestampMs(uuid: Uint8Array): number {
    let ms = 0;
    for (let i = 0; i < 6; i++) {
        ms = ms * 256 + uuid[i];
    }
    return ms;
}

export function decode(text: string): Decoded {
    const id = parseTypeId(text);
    const version = id.uuid[6] >> 4;
    return {
        prefix: id.prefix,
        suffix: encodeSuffix(id.uuid),
        uuid: uuidToString(id.uuid),
        uuidVersion: version,
        date: version === 7 ? new Date(timestampMs(id.uuid)) : undefined,
    };
}

/** Splits text into an ID and the spaces and quotes around it. */
export function unwrap(text: string): { before: string; core: string; after: string } {
    const before = /^[\s"'`]*/.exec(text)![0];
    const rest = text.slice(before.length);
    const core = rest.replace(/[\s"'`]+$/, "");
    return { before, core, after: rest.slice(core.length) };
}

/**
 * Monotonic UUIDv7 generator: every ID sorts strictly after the previous one,
 * even within one millisecond, using the 12-bit rand_a field as a counter
 * (RFC 9562, section 6.2, method 1). Same scheme as the C library.
 */
export class Generator {
    private lastMs = 0;
    private counter = 0;

    constructor(
        private readonly now: () => number = Date.now,
        private readonly random: (n: number) => Uint8Array = (n) => randomBytes(n),
    ) {}

    next(prefix = ""): TypeId {
        requireValidPrefix(prefix);
        const rnd = this.random(10);
        const ms = this.now();
        if (ms > this.lastMs) {
            // New millisecond: seed the counter in its lower half to leave room.
            this.lastMs = ms;
            this.counter = ((rnd[0] << 8) | rnd[1]) & 0x07ff;
        } else if (this.counter < 0x0fff) {
            // Same millisecond, or the clock went backwards: keep lastMs.
            this.counter++;
        } else {
            // Counter exhausted: borrow the next millisecond.
            this.lastMs++;
            this.counter = 0;
        }
        const u = new Uint8Array(16);
        u.set(rnd, 6);
        let t = this.lastMs;
        for (let i = 5; i >= 0; i--) {
            u[i] = t % 256;
            t = Math.floor(t / 256);
        }
        u[6] = 0x70 | (this.counter >> 8);
        u[7] = this.counter & 0xff;
        u[8] = (u[8] & 0x3f) | 0x80;
        return { prefix, uuid: u };
    }
}

/** Matches a TypeID with a prefix inside larger text (used by the hover provider). */
export const TYPEID_IN_TEXT = /(?<![A-Za-z0-9_])[a-z](?:[a-z_]{0,61}[a-z])?_[0-7][0-9a-hjkmnp-tv-z]{25}(?![A-Za-z0-9_])/g;
