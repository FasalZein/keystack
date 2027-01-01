/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  const data = JSON.parse(query);
  const items: Item[] = [];
  for (const row of data.calculations) {
    items.push({id: String(items.length), title: row.result, subtitle: row.expression, icon: "number.square"});
  }
  if (!items.length) return {kind: "detail", markdown: "No results in your ledger yet."};
  return {kind: "list", items};
}
