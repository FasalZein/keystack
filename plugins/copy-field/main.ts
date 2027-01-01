/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  const row = JSON.parse(query);
  const label = row.name || row.title || row.path || row.process || row.text || row.keyword;
  host("copy", row.part + ": " + label);
  return {kind: "detail", markdown: "Copied"};
}
