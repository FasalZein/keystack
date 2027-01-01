/// <reference path="../../src/exthost/keystack.d.ts" />
// A password typed into a field with sites: the script gets a stand-in such as
// {secret:answer:1f3a…:pin}, the launcher fills it in for api.example.org only and
// hides it in the answer. The script never reads the password.
function main(): View {
  if (!submitted) {
    return {
      kind: "form", title: "Sign in", submitLabel: "Sign in",
      fields: [
        { kind: "text", id: "user", label: "User" },
        { kind: "secret", id: "pin", label: "PIN", sites: ["api.example.org"] },
      ],
    };
  }
  const answer = host("http", {
    url: "https://api.example.org/login",
    method: "POST",
    headers: { "content-type": "application/json" },
    body: JSON.stringify({ user: String(fields.user), pin: String(fields.pin) }),
  });
  return { kind: "detail", markdown: "Status " + answer.status + "\n\n" + answer.body };
}
