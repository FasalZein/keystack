/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  const prefs = JSON.parse(query).settings;
  const message = prefs.duration + (prefs.pause === "true" ? " then stretch" : " to write");
  return {kind: "detail", markdown: message};
}
