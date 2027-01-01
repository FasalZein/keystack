/// <reference path="keystack.d.ts" />
function main(): View {
  if (submitted && typeof fields.note === "string") {
    host("set", "note", fields.note);
    host("toast", "Note saved");
  }
  const note = host("get", "note") || "Demo note";
  return {kind: "form", title: "Pocket note", submitLabel: "Save", fields: [
    {kind: "textarea", id: "note", label: "Note", value: note}
  ]};
}
