/// <reference path="../../src/exthost/keystack.d.ts" />
function main(): View {
  const row = JSON.parse(query);
  let title = row.title;
  let address = row.address;
  if (row.part === "file.row.actions") {
    const raw = row.path;
    const drive = raw.length >= 3 && "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz".includes(raw[0]) && raw[1] === ":" && (raw[2] === "\\" || raw[2] === "/");
    const path = drive || raw.startsWith("\\\\") ? raw.split("\\").join("/") : raw;
    title = path.split("/").pop();
    address = (path.startsWith("/") ? "file://" : "file:///") + path.split("%").join("%25").split("#").join("%23").split("?").join("%3F").split("\\").join("%5C");
  }
  title = title.split("\\").join("\\\\").split("[").join("\\[").split("]").join("\\]");
  address = address.split(" ").join("%20").split("<").join("%3C").split(">").join("%3E");
  if (address && !title.includes("\n") && !address.includes("\n")) {
    host("copy", "[" + title + "](<" + address + ">)");
  }
  return { kind: "detail", markdown: "Copied" };
}
