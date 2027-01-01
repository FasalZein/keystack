/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  const data = JSON.parse(query);
  const definition = data.entry[0] || "No definition";
  return {kind: "detail", markdown: "# " + data.word + "\n\n" + definition};
}
