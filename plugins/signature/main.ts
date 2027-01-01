/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  if (query || action !== "closing") throw new Error("Unexpected input");
  return {kind: "detail", markdown: ["Best wishes,", "Alex"].join(" ")};
}
