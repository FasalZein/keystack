/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  if (query) throw new Error("Unexpected input");
  if (action === "list") return {kind: "list", items: [
    {id: "recap", title: "Copy meeting recap", subtitle: "Decisions and next steps"},
    {id: "plan", title: "Copy daily plan", subtitle: "Three priorities"},
  ]};
  if (action === "recap") host("copy", "Decisions:\n\nNext steps:\n");
  if (action === "plan") host("copy", "Today:\n1. \n2. \n3. ");
  return {kind: "detail", markdown: "Copied"};
}
