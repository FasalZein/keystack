// Erasable TypeScript. Search returns list rows; activating one shows a detail view.
const colors: string[] = demoColors();
if (action === "show" && colors.includes(itemId)) return "Selected: " + itemId;
return colors
  .filter((name: string) => name.toLowerCase().includes(query.toLowerCase()))
  .map((name: string) => [name, name, "show", "Show color"]);
