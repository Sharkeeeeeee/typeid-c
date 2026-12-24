import * as vscode from "vscode";
import {
    Decoded, Generator, TYPEID_IN_TEXT, decode, formatTypeId, isValidPrefix, parseTypeId, parseUuid, unwrap, uuidToString,
} from "./typeid";

const MAX_HOVER_LINE = 10_000;
const MAX_COUNT = 10_000;

/** One generator for the whole session, so IDs created here are strictly ascending. */
const generator = new Generator();

function config(): vscode.WorkspaceConfiguration {
    return vscode.workspace.getConfiguration("typeid");
}

function messageOf(e: unknown): string {
    return e instanceof Error ? e.message : String(e);
}

/** Asks for a prefix; returns undefined if the user cancelled. */
async function askPrefix(title: string): Promise<string | undefined> {
    return vscode.window.showInputBox({
        title,
        prompt: "Type prefix, for example user or order. Leave empty for none.",
        value: config().get("defaultPrefix", ""),
        validateInput: (value) =>
            isValidPrefix(value)
                ? undefined
                : "Use at most 63 lowercase letters or underscores, starting and ending with a letter.",
    });
}

/** Asks how many IDs to create; returns undefined if the user cancelled. */
async function askCount(title: string): Promise<number | undefined> {
    const valid = (value: string) => /^[0-9]{1,5}$/.test(value.trim()) && +value >= 1 && +value <= MAX_COUNT;
    const text = await vscode.window.showInputBox({
        title,
        prompt: "How many TypeIDs? They are inserted one per line.",
        value: "10",
        validateInput: (value) => (valid(value) ? undefined : `Enter a whole number from 1 to ${MAX_COUNT}.`),
    });
    return text !== undefined && valid(text) ? Number(text) : undefined;
}

function newIds(prefix: string, count: number): string[] {
    return Array.from({ length: count }, () => formatTypeId(generator.next(prefix)));
}

/** The TypeID on this line that touches the given position. */
function findTypeId(document: vscode.TextDocument, position: vscode.Position): { text: string; start: number } | undefined {
    const line = document.lineAt(position.line).text;
    if (line.length > MAX_HOVER_LINE) {
        return undefined;
    }
    for (const m of line.matchAll(TYPEID_IN_TEXT)) {
        if (position.character >= m.index && position.character <= m.index + m[0].length) {
            return { text: m[0], start: m.index };
        }
    }
    return undefined;
}

function describe(d: Decoded): string {
    const parts = [`Prefix: ${d.prefix || "(none)"}`, `UUID: ${d.uuid}`, `UUID version: ${d.uuidVersion}`];
    if (d.date) {
        parts.push(`Created: ${d.date.toISOString()}`);
    }
    return parts.join("   |   ");
}

async function copyNew(prefix: string, count: number): Promise<void> {
    const ids = newIds(prefix, count);
    await vscode.env.clipboard.writeText(ids.join("\n"));
    vscode.window.setStatusBarMessage(count === 1 ? `Copied ${ids[0]}` : `Copied ${count} TypeIDs`, 4000);
}

/** Replaces every selection with `count` new IDs, one per line, or copies them if no editor is open. */
async function insertNew(prefix: string, count: number): Promise<void> {
    const editor = vscode.window.activeTextEditor;
    if (!editor || editor.document.isClosed) {
        await copyNew(prefix, count);
        return;
    }
    const edits = editor.selections.map((sel) => {
        // Keep the following lines aligned with the first one.
        const before = editor.document.lineAt(sel.start.line).text.slice(0, sel.start.character);
        const indent = /^\s*/.exec(before)![0];
        return { sel, text: newIds(prefix, count).join(`\n${indent}`) };
    });
    const ok = await editor.edit((edit) => {
        for (const { sel, text } of edits) {
            edit.replace(sel, text);
        }
    });
    if (!ok) {
        vscode.window.showErrorMessage("TypeID: the editor rejected the edit (is the file read-only?).");
    }
}

async function generate(): Promise<void> {
    const prefix = await askPrefix("Generate TypeID");
    if (prefix !== undefined) {
        await insertNew(prefix, 1);
    }
}

async function generateMany(): Promise<void> {
    const title = "Generate Multiple TypeIDs";
    const prefix = await askPrefix(title);
    if (prefix === undefined) {
        return;
    }
    const count = await askCount(title);
    if (count !== undefined) {
        await insertNew(prefix, count);
    }
}

async function generateToClipboard(): Promise<void> {
    const prefix = await askPrefix("Generate TypeID and copy");
    if (prefix !== undefined) {
        await copyNew(prefix, 1);
    }
}

async function decodeSelection(): Promise<void> {
    const editor = vscode.window.activeTextEditor;
    let text = "";
    if (editor) {
        const sel = editor.selection;
        text = sel.isEmpty
            ? (findTypeId(editor.document, sel.active)?.text ?? "")
            : unwrap(editor.document.getText(sel)).core;
    }
    if (!text) {
        const input = await vscode.window.showInputBox({
            title: "Decode TypeID",
            prompt: "Paste a TypeID, for example user_01h455vb4pex5vsknk084sn02q",
        });
        text = unwrap(input ?? "").core;
    }
    if (!text) {
        return;
    }
    let d: Decoded;
    try {
        d = decode(text);
    } catch (e) {
        vscode.window.showErrorMessage(`Not a valid TypeID: ${messageOf(e)}`);
        return;
    }
    const pick = await vscode.window.showInformationMessage(describe(d), "Copy UUID", "Copy suffix");
    if (pick === "Copy UUID") {
        await vscode.env.clipboard.writeText(d.uuid);
    } else if (pick === "Copy suffix") {
        await vscode.env.clipboard.writeText(d.suffix);
    }
}

/**
 * Converts the ID in every selection, keeping the quotes and spaces around it.
 * Selections that fail to convert are left unchanged and reported.
 */
async function convertSelections(what: string, convert: (text: string) => string): Promise<void> {
    const editor = vscode.window.activeTextEditor;
    if (!editor) {
        vscode.window.showWarningMessage(`TypeID: open a file and select the ${what} to convert.`);
        return;
    }
    const selections = editor.selections.filter((s) => !s.isEmpty);
    if (selections.length === 0) {
        vscode.window.showWarningMessage(`TypeID: select the ${what} to convert.`);
        return;
    }
    const results = new Map<vscode.Selection, string>();
    let firstError: string | undefined;
    let failed = 0;
    for (const sel of selections) {
        const { before, core, after } = unwrap(editor.document.getText(sel));
        try {
            results.set(sel, before + convert(core) + after);
        } catch (e) {
            failed++;
            firstError ??= messageOf(e);
        }
    }
    if (results.size > 0) {
        const ok = await editor.edit((edit) => {
            for (const [sel, text] of results) {
                edit.replace(sel, text);
            }
        });
        if (!ok) {
            vscode.window.showErrorMessage("TypeID: the editor rejected the edit (is the file read-only?).");
            return;
        }
    }
    if (failed > 0) {
        vscode.window.showErrorMessage(`TypeID: ${failed} of ${selections.length} selection(s) left unchanged. ${firstError}`);
    }
}

async function toUuid(): Promise<void> {
    await convertSelections("TypeID", (text) => uuidToString(parseTypeId(text).uuid));
}

async function fromUuid(): Promise<void> {
    const prefix = await askPrefix("Convert UUID to TypeID");
    if (prefix !== undefined) {
        await convertSelections("UUID", (text) => formatTypeId({ prefix, uuid: parseUuid(text) }));
    }
}

class TypeIdHoverProvider implements vscode.HoverProvider {
    provideHover(document: vscode.TextDocument, position: vscode.Position): vscode.Hover | undefined {
        if (!config().get("hover.enabled", true)) {
            return undefined;
        }
        const found = findTypeId(document, position);
        if (!found) {
            return undefined;
        }
        const d = decode(found.text);
        // Everything below comes from a validated parse (lowercase letters, digits,
        // hex and fixed punctuation), so it is safe to show as markdown.
        const md = new vscode.MarkdownString(undefined, true);
        md.appendMarkdown(`**TypeID** \`${found.text}\`\n\n`);
        md.appendMarkdown(`| | |\n|---|---|\n`);
        md.appendMarkdown(`| Prefix | \`${d.prefix}\` |\n`);
        md.appendMarkdown(`| UUID | \`${d.uuid}\` |\n`);
        md.appendMarkdown(`| UUID version | ${d.uuidVersion} |\n`);
        if (d.date) {
            md.appendMarkdown(`| Created | ${d.date.toISOString()} |\n`);
        }
        const end = found.start + found.text.length;
        return new vscode.Hover(md, new vscode.Range(position.line, found.start, position.line, end));
    }
}

export function activate(context: vscode.ExtensionContext): void {
    context.subscriptions.push(
        vscode.commands.registerCommand("typeid.generate", generate),
        vscode.commands.registerCommand("typeid.generateMany", generateMany),
        vscode.commands.registerCommand("typeid.generateToClipboard", generateToClipboard),
        vscode.commands.registerCommand("typeid.decode", decodeSelection),
        vscode.commands.registerCommand("typeid.toUuid", toUuid),
        vscode.commands.registerCommand("typeid.fromUuid", fromUuid),
        vscode.languages.registerHoverProvider({ pattern: "**" }, new TypeIdHoverProvider()),
    );
}

export function deactivate(): void {}
