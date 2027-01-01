# Vendored verify (test dependency only)

Blood v0.0.26, commit 5e39bf1df33b6f948a10ad29dc8060682bf0233d, pkg/verify tree 3bddd1c60ee61dbc9ada8046b231debdde22f9b4. MIT, see LICENSE.

From the workspace root, with a clean destination and BLOOD_REPO pointing to a local clone of https://github.com/anomalyco/blood:

```sh
git -C "$BLOOD_REPO" archive v0.0.26 pkg/verify | tar -xf - -C libs --strip-components=1
git -C "$BLOOD_REPO" show v0.0.26:LICENSE > libs/verify/LICENSE
```

Keep upstream files unmodified. Update with the compiler pin.
