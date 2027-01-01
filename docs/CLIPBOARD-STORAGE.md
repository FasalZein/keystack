# Clipboard history on disk

`clipboard.tsv` lives in the data folder (`~/.switchblade-studio/share` or `$SWITCHBLADE_HOME/share`), mode `0600`.

## Plain

One clip per line, tab-separated (`src/clipboard/clipboard_store.blood`). Rows this version cannot read are kept raw and written back unchanged.

The file may be as large as the settings allow: text up to the largest storage limit with a number (5 GB), doubled by the escapes, about 11 GB (`STORE_HISTORY_MAX_BYTES`). Reading and saving use the same limit. Keystack versions before this one read at most 16 MB: they leave a larger file untouched and say it could not be read.

## A file that cannot be read

A plain `clipboard.tsv` that cannot be read (no permission, not UTF-8, a folder in its place) is never written over, neither at a start nor when it turns unreadable while Keystack runs, and the Clipboard part stays on. The table at the top of `src/clipboard/clip_beside.blood` says who writes and deletes which file. The person is told once, and copies are saved in `clipboard-new.tsv` beside it (`0600`). If that file cannot be read either, the next name is taken, up to `clipboard-new-5.tsv`.

The files are joined at a start, at a save, or when the Clipboard view opens, once `clipboard.tsv` can be read or is gone. A join first renames each file to a name of its own (`clipboard-join-<n>.tsv`), then reads it, saves the joined history, and only then deletes it. A name left by a crash is joined at the next start or save. Until no such file is left, no picture is deleted, because a list not read yet may name it. The same words in both stay one clip: the newer copy with its formatting and source, and the pin and name of either.

The file beside has the format of `clipboard.tsv` and two more kinds of row (`src/clipboard/clip_gone.blood`), which never reach `clipboard.tsv`:
- `#gone<TAB><second><TAB>all|loose|clear<TAB><hash>`: a delete, a yes to clips past the limits, or a Clear. The join deletes the clips with the same words or picture (by a SHA-256 hash, cut to 16 bytes) copied at or before that second; for Clear every unpinned clip up to then. So a deleted text leaves its hash in this file until the join. Undo takes the row out.
- `#known<TAB><hash>`: this clip came from `clipboard.tsv`, so it is not new to a copy that deleted it since.

A clip that is missing in `clipboard.tsv` at the join counts as deleted only with proof: one of these rows, a `#cleared` span, or another running copy that joined this copy's file beside and so saved `clipboard.tsv` since. Without proof it comes in again, because a backup or an empty file may have been put in place of the broken one. So a clip that another running copy deleted just before the file broke can come back once. Both kinds of row are dropped when somebody renames a file beside to `clipboard.tsv`.

When `clipboard.tsv` is moved away while pictures are left, the clips beside come in and recording goes on. Before the new `clipboard.tsv` is saved, `clipboard-pictures-kept.txt` (`0600`, `src/clipboard/clip_pictures_kept.blood`) lists the pictures no clip names. They are not deleted until the file is back and names them, or the person moves `clip-images` away, as the message at each start says.

Nothing is saved beside it when the history may be encrypted: encryption is on, `overrides.tsv` cannot be read (or is missing while the bytes of `clipboard.tsv` cannot be seen), `clipboard-generation` exists, or a picture in `clip-images` is sealed or cannot be read. Copies then stay in memory until the file can be read, and the message says that they are lost at quit.

An encrypted history that cannot be opened has no file beside it either. That holds too for a sealed `clipboard.tsv` that appears while a copy without its key runs: it is never written over, and new copies stay in memory.

## Two running copies

A save never writes `clipboard.tsv` over blindly (`src/clipboard/clip_join.blood`). Each copy keeps the text it last read or wrote. Before a save it reads the file again (for the encrypted file: the decrypted text without the counter line); when another copy saved in between, its rows are joined against that base: rows added there are taken, rows deleted there go (unless their pin changed here), rows deleted here stay deleted, and a pin changed only there is taken. A row is the same row when kind, copy time and text (or picture path) match; an edited clip counts as deleted and added. A file that is not another copy's save takes nothing, no deletions and no rows: a sealed file whose counter line is lower than the one this copy last read or wrote (or has no line after one was seen), a plain file while encryption is on, and a file this computer's key does not open. Such a file was put there from outside (a backup, a copy from another computer) while Keystack ran; the next save writes this copy's rows over it, so it is gone unless the person kept a copy (at the next start without a save in between, the older or plain file is asked about instead). After a join the paste stack keeps only rows that still exist, the selection follows its row and the Clipboard view shows the joined rows. Not covered: two saves whose read and write interleave within one save (the later write wins), and a copy that never read the file (no base: it writes as before). Cost, measured on Ash (5,000 rows of 3,000 bytes, 15 MB): a join takes 52 ms (12.7 s with the first pairwise version); the extra read and decrypt before an ordinary sealed save takes 6 ms next to 236 ms for the save, so no file-identity shortcut was added.

### Rows that are not clips

Three kinds of row hold no text of a clip; an older build that reads them skips them (it shows none as a clip) and drops them at its next save.
- `#keep<TAB>pinned`: the file was written under Keep After Quitting Pinned Copies or Nothing, so a row missing from it may only be kept off disk: a join does not delete it (a pin it had there goes).
- `#cleared<TAB><from><TAB><to>`: Delete Entries From the Last N, as copy seconds. A span is an event: each running copy applies it once, when it first meets it, to the unpinned rows it holds then; rows in the file that carries it stay (its writer applied it), and so does a clip pinned then and unpinned later or one imported later with an old copy time. The copy that made it also applies it to the rows it joins from a file that does not carry it yet. The newest 16 spans stay in the file.
- `#deleted<TAB><copy second><TAB><delete second>`: a pinned clip deleted under Pinned Copies or Nothing, without its text, its length or a hash of it. A join with a `#keep` file deletes the pinned row with that copy time the file left out; an unpin leaves no mark, so the other copy keeps that row unpinned. The newest 16 stay; all go at the first save under Everything.

Retention 8 hours and 6 months are stored as `R` 7 and 8; an older build reads both as 3 months.

## Encrypted (`clipboard.encrypt` on)

The file is an `SBCE1` envelope (`src/clipboard/clip_crypto.blood`): 8-byte header, 12-byte nonce, AES-256-GCM ciphertext and tag. The header and the file name are the authenticated data. The 32-byte key stays in the OS secret store of this computer.

Since the generation counter the sealed text starts with one line:

```
#keystack-generation<TAB><n><LF>
<the plain TSV as above>
```

- Every encrypted write puts n = (stored n, or 0) + 1 there, writes `clipboard.tsv`, and only then writes n to `clipboard-generation` (`0600`, config folder: `~/.switchblade-studio/config` or `$SWITCHBLADE_HOME/config`). A failed counter write leaves the file one ahead, which is not "older".
- A file without the line was written by a version that knows no counter (an older build, a downgrade, a dev or merge build on the same home): it is taken as it is, never called older, and gets the line at the next save. Only a line with a lower n is older. So an old backup from before the counter, put back, is not noticed either.
- On load the counter file is read first, then `clipboard.tsv` (a save by a second copy in between makes the file newer, never "older"). Only a file whose n is LOWER than the stored one is older than the last saved history. A missing or unreadable counter file raises nothing. Before the person is asked, the counter and the file are compared once more: when either changed during the read (a second copy saving at that moment), the history is read again.
- An older file, or a plain `clipboard.tsv` under encryption without the interrupted-switch marker (`clip-encrypt.migrating`, read again after the file), is not taken silently. Nothing is shown from it and nothing is saved over it; copies made meanwhile (text and pictures) are held in memory and joined after the choice. The Clipboard view asks in the question window (`src/clipboard/clip_doubt.blood`):
  - **Use it** (Cmd Return, Ctrl Enter on Windows and Linux): an older file is taken and the counter set to its n; a plain file is encrypted the way switching encryption on does.
  - **Keep it aside** (Return): `clipboard.tsv` and the `clip-images` folder are moved together, by rename with their names unchanged (so the pictures still open), into a new `0700` folder `clipboard-aside-<YYYY-MM-DD HH.MM.SS local time>` beside the history, and a new history starts. The move runs in `<folder>.partial`, renamed at the end; at the next start a half-done move is finished (the history file is inside) or undone (only the pictures are inside: they go back). An orphan sweep never sees the kept-aside pictures. Nothing is deleted.
  - Escape closes the question without choosing; opening Clipboard History again asks again.
  - An older file found while a switch of encryption was interrupted is asked about first; either answer ends the locked state and the switch is finished by the read that follows.
- A saved history that cannot be opened (the key read was denied or failed) is not shown as empty: one line above the new copies says "Your saved clipboard is locked. New copies are kept until you quit.", and Try Again sits in the actions menu (opening Clipboard History again tries again too). Text and pictures copied meanwhile are held in memory and joined when it opens; they are lost at quit when it never opens.

Not noticed: restoring the whole home folder (the counter file comes back with the old history), an older file while the counter file is gone, and an old file without the counter line. A rare race stays: two copies saving at the same moment can leave the file one generation below the counter (one copy's file lands last, the other copy's counter lands last); the next start then asks once although nothing was restored. "Use it" is the right answer then.

## Clip names (Rename Clip)

A named clip's row carries a 13th column: the escaped name (one line, at most 200 bytes). Columns 8-12 are then written too, empty when unused (an empty image-size column). The name is part of the row, so it is sealed with the file under encryption, joined between running copies (a name changed only in the other copy is taken, one changed here stays), and gone when the clip is deleted, expired or cleared. Builds before names read rows of 10 or more columns and ignore the rest: they show the clip without its name and drop the name at their next save; the clip itself is kept.

## More clips than the limits allow

A file can hold more clips than History Size or Storage Limit allow: older versions kept rows past 20,000 in it without showing them. All rows load, and reading them deletes nothing. A copy pushes out the oldest clips until it has room for itself (its place, and its own size under the storage limit), and only while the clips before it are within the limits. Any other surplus stands, however it came: an older file, an Undo, another running copy, a lower limit set from outside Settings (src/clipboard/clip_hold.blood). New copies are then saved beside it and push none out. The Clipboard view asks; a yes deletes exactly the clips the question counted, after its Undo time, except those pinned, changed or brought back since. Keep, or Return, is the answer until a limit changes or the next start. The file keeps its form, so an older version still reads it. Clips past the time limit go as always.
