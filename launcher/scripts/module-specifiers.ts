// The modules a built file imports, for scripts/admin-ui-dist.ts: only real import and export statements count, never
// words in a comment or a string. A regex over the text took `/** where a step from "nothing set" lands */` (a comment
// tsc copies into the declarations) for an import of a package called "nothing set" and failed build:admin-ui (32.17).
//
// A bundle is JavaScript and may hold regular expressions and strings with quotes in them, so Bun's own parser reads it.
// A declaration file (.d.ts) is read from tokens instead: Bun's parser drops type-only imports (`import type`,
// `import("./x").T`), which are most of what declarations import. Declarations hold no regular expressions, JSX or
// division, so comments, strings and template literals are all a tokenizer has to know to step over.

/** A name, a string literal (its value), or one character of punctuation, and where it sits in the text. */
export interface Token {
  kind: "name" | "string" | "punct";
  text: string;
  start: number;
  end: number;
}

const NAME_START = /[A-Za-z_$\u0080-\uffff]/;
const NAME_PART = /[\w$\u0080-\uffff]/;
const LINE_END = /[\n\r\u2028\u2029]/;

/** The tokens of a declaration file. Comments and the text of template literals are skipped (a `${...}` inside one is
 * tokenized, it is a type); numbers are skipped; a backslash in a string keeps the character after it. */
export function declarationTokens(text: string): Token[] {
  const out: Token[] = [];
  const braces: ("brace" | "template")[] = [];
  const n = text.length;
  let i = 0;
  // the text of a template literal, from just past its backtick or a `}` that closes one of its `${`, up to and past
  // its closing backtick or the next `${` (whose tokens the main loop reads until the `}` that closes it)
  const template = () => {
    while (i < n) {
      const c = text[i];
      if (c === "\\") {
        i += 2;
      } else if (c === "`") {
        i++;
        return;
      } else if (c === "$" && text[i + 1] === "{") {
        braces.push("template");
        i += 2;
        return;
      } else i++;
    }
  };
  while (i < n) {
    const c = text[i];
    if (/\s/.test(c)) i++;
    else if (c === "/" && text[i + 1] === "/") {
      i += 2;
      while (i < n && !LINE_END.test(text[i])) i++;
    } else if (c === "/" && text[i + 1] === "*") {
      const e = text.indexOf("*/", i + 2);
      i = e < 0 ? n : e + 2;
    } else if (c === '"' || c === "'") {
      let j = i + 1;
      let value = "";
      while (j < n && text[j] !== c && !LINE_END.test(text[j])) {
        if (text[j] === "\\") {
          value += text[j + 1] ?? "";
          j += 2;
        } else value += text[j++];
      }
      if (text[j] === c) j++; // an unterminated string ends at its line
      out.push({ kind: "string", text: value, start: i, end: j });
      i = j;
    } else if (c === "`") {
      i++;
      template();
    } else if (c === "}" && braces[braces.length - 1] === "template") {
      braces.pop();
      i++;
      template();
    } else if (NAME_START.test(c)) {
      let j = i + 1;
      while (j < n && NAME_PART.test(text[j])) j++;
      out.push({ kind: "name", text: text.slice(i, j), start: i, end: j });
      i = j;
    } else if (/[0-9]/.test(c)) {
      i++;
      while (i < n && /[\w.]/.test(text[i])) i++;
    } else {
      if (c === "{") braces.push("brace");
      else if (c === "}") braces.pop();
      out.push({ kind: "punct", text: c, start: i, end: i + 1 });
      i++;
    }
  }
  return out;
}

const punct = (t: Token[], k: number, c: string) => t[k]?.kind === "punct" && t[k].text === c;
/** a keyword is a name that is not a member (`x.from` is a property) */
const keyword = (t: Token[], k: number, word: string) => t[k]?.kind === "name" && t[k].text === word && !punct(t, k - 1, ".");

/** The module specifiers a declaration file imports, in order: `import ... from "m"`, `export ... from "m"`,
 * `import "m"`, the import type `import("m")` and `import x = require("m")`. Comments and strings name none. */
export function declarationSpecifiers(text: string): string[] {
  const t = declarationTokens(text);
  const specs: string[] = [];
  for (let k = 0; k < t.length; k++) {
    // `from` right before a string is only ever an import's or a re-export's
    if ((keyword(t, k, "from") || keyword(t, k, "import")) && t[k + 1]?.kind === "string") specs.push(t[k + 1].text);
    else if ((keyword(t, k, "import") || (keyword(t, k, "require") && punct(t, k - 1, "="))) && punct(t, k + 1, "(") && t[k + 2]?.kind === "string") specs.push(t[k + 2].text);
  }
  return specs;
}

/** `text` without the side-effect imports (`import "m";`) whose specifier `drop` picks, each with its line break. */
export function dropSideEffectImports(text: string, drop: (spec: string) => boolean): string {
  const t = declarationTokens(text);
  let out = "";
  let at = 0;
  for (let k = 0; k < t.length; k++) {
    if (!keyword(t, k, "import") || t[k + 1]?.kind !== "string" || !drop(t[k + 1].text)) continue;
    let end = punct(t, k + 2, ";") ? t[k + 2].end : t[k + 1].end;
    end += /^\r?\n/.exec(text.slice(end))?.[0].length ?? 0;
    out += text.slice(at, t[k].start);
    at = end;
  }
  return out + text.slice(at);
}

const bundleScanner = new Bun.Transpiler({ loader: "js" });

/** The module specifiers a built bundle imports: its import statements, re-exports (`export ... from`) and `import()`
 * of a string, read by Bun's parser. Throws when the bundle does not parse. */
export function bundleSpecifiers(js: string): string[] {
  return bundleScanner
    .scanImports(js)
    .filter((i) => i.kind === "import-statement" || i.kind === "dynamic-import")
    .map((i) => i.path);
}
