/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  if (query) throw new Error("Unexpected input");
  const text = "One thing at a time";
  if (action === "copy") host("copy", text);
  return {kind: "detail", markdown: text};
}
