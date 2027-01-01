/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  const value = JSON.parse(query);
  return {kind: "detail", markdown: "Length: " + value.text.length};
}
