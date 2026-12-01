// The user groups of enshrouded_server.json on the Server settings page: what a save sends. The backend
// (kiln_manage::server::settings::validate) keeps every field of an existing group the save leaves out as the file has
// it, so the page sends only what was changed on it: a hand edit made in the file while the page was open survives
// unless the page changed that same field.

export interface Group { name: string; originalName?: string; password: string; reservedSlots: number; [field: string]: unknown }

/** The rows as the page edits them: a group read from the file carries the name it has there (`originalName`), so a
 *  rename, even as the first edit, still finds it; a group added on the page has `originalName: ""` (new). */
export function withOriginalNames(groups: Group[]): Group[] {
  return groups.map((g) => (g.originalName === undefined ? { ...g, originalName: g.name } : g));
}

/** The userGroups a save sends. A group the file has: its name and originalName, plus the fields that differ from the
 *  file as last read. A new group (no file group of that originalName): the whole row. Matched to the file's groups like
 *  the backend does it: by originalName, two groups of one name in turn. */
export function groupsToSave(rows: Group[], fileGroups: Group[]): Record<string, unknown>[] {
  const left = new Map<string, Group[]>();
  for (const g of fileGroups) left.set(g.name, [...(left.get(g.name) ?? []), g]);
  return rows.map((row) => {
    const file = row.originalName ? left.get(row.originalName)?.shift() : undefined;
    if (!file) return { ...row };
    const out: Record<string, unknown> = { name: row.name, originalName: row.originalName };
    for (const [k, v] of Object.entries(row)) {
      if (k !== "name" && k !== "originalName" && v !== undefined && JSON.stringify(v) !== JSON.stringify(file[k])) out[k] = v;
    }
    return out;
  });
}
