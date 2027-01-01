/// <reference path="keystack.d.ts" />
function main(): View {
  const notes: string[] = ["Amber", "Azure", "Rose"];
  if (action === "show") return {kind: "detail", title: itemId, markdown: "Selected: " + itemId};
  const items: Item[] = [];
  for (const name of notes) {
    if (name.toLowerCase().includes(query.toLowerCase())) {
      items.push({id: name, title: name, detail: "Shade: " + name, actions: [{id: "show", title: "Show color"}]});
    }
  }
  return {kind: "list", items, showDetail: true};
}
