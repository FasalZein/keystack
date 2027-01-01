/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  const data = JSON.parse(query);
  const items: Item[] = [];
  for (const row of data.rows) {
    items.push({ id: row.id, title: row.subtitle + " · " + row.title });
  }
  return { kind: "list", items };
}
