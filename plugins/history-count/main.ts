/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  const count = JSON.parse(query).calculations.length;
  return {kind: "detail", markdown: count === 1 ? "1 calculation" : count + " calculations"};
}
