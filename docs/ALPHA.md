# Keystack alpha: read this first

Keystack is a launcher for the Mac. Press two keys, type a few letters, press Return: it opens apps, finds files, calculates, converts units, and keeps a list of what you copied.

It is made from Anomaly's Switchblade, which is open source (MIT license). Keystack is not connected with Anomaly and not supported by them. Please don't send them questions about it.

This is an **alpha**: an early version. Things will break. Don't keep anything in it that you have nowhere else.

**You need** a Mac with an Apple chip (M1 or newer) and macOS 15 or newer.

## Open it the first time

macOS does not know who made this app, so it stops it once. That is expected. Only go on if the file comes from the [releases page of Keystack](https://github.com/FasalZein/keystack/releases), or directly from a person you trust.

1. Double-click the zip. You get **Keystack**.
2. Drag Keystack into your **Applications** folder. Do this before you open it.
3. Double-click Keystack. macOS says it could not check the app. Click **Done**, not "Move to Trash".
4. Open **System Settings**, then **Privacy & Security**. Scroll down to the line about Keystack and click **Open Anyway**.
5. Confirm with your password or Touch ID, then click **Open Anyway** once more.

If macOS says the app is **damaged**, the file broke on the way. Delete it and ask for a new one.

## The first minute

- Keystack shows three short pages. You can skip them.
- **Option + Space** opens and closes it. If Raycast or Alfred is running and uses those keys, Keystack picks others and shows them on the first page. You can change them there.
- There is no icon in the Dock. Look for Keystack in the menu bar at the top.
- To quit: click the Keystack icon in the menu bar and choose **Quit Keystack**.
- To see it again after quitting, open it from Applications. To start it with your Mac, turn on **Launch at Login** in its settings.

## What macOS asks, and why

Every permission is optional. Say no, and the rest still works. You can change your mind in System Settings, Privacy & Security.

| macOS asks for | Keystack uses it to | Without it |
|---|---|---|
| Accessibility | paste into other apps, move windows, expand snippets | it copies, and you paste yourself with Command + V |
| Desktop, Documents, Downloads | find your files by name | files in those folders are not found |
| Calendar, Reminders | show and add events and reminders | the schedule stays empty |
| Contacts | find people | people are not found |
| Camera | the camera preview and QR codes | no preview |
| Automation (control of another app) | show what is playing, list browser tabs | those lists stay empty |
| Bluetooth | connect your headphones and other devices | that list stays empty |
| Notifications | tell you when a timer ends | no message from macOS |

The questions about Desktop, Documents and Downloads can come right after the first pages, because Keystack then looks up your file names.

## What you should know

- **It remembers what you copy**, text and pictures, for three months, on your Mac only and not encrypted. It skips what password managers mark as secret. You can switch this off or encrypt it in the settings, under Clipboard.
- **It uses the internet** for weather, exchange rates, previews of links and translation. Text you translate goes to Google. For the weather it guesses your town from your internet address.
- **Ask AI needs another program**, for example OpenCode (opencode.ai). Without one, Keystack tells you what is missing. Everything else works without it.
- A few screens are for programmers, such as Ports. Some of them ask for extra tools. You can ignore them.

## What may go wrong

- Option + Space does nothing: another app uses the same keys. Open Keystack from Applications and choose other keys in its settings.
- Pasting does nothing although you allowed Accessibility: remove Keystack from the Accessibility list with the minus button, then add it again.
- The older names "Switchblade" and "Switchblade Studio" still appear in a few places. That is the same app.

Tell us on the [issues page](https://github.com/FasalZein/keystack/issues): what you did, what happened, and the version. Everybody can read what you write there, so leave private things out. You see the version when you click the round button at the bottom left.

## A newer version

This alpha does not update itself. Newer versions are on the [releases page](https://github.com/FasalZein/keystack/releases). When you have the new file: quit Keystack, drag the new one into Applications, choose **Replace**, and do the steps under "Open it the first time" again. Your settings stay. macOS may ask for the permissions again, and for Accessibility you may have to remove the old entry first.

## Remove it

1. If you changed any of these in Keystack, set them back first: turn off **Launch at Login** and **Hyperkey**, and run **Restore Spotlight ⌘Space** if you gave Keystack the Command + Space keys.
2. Quit Keystack and drag it from Applications to the Trash.
3. In the Finder choose Go, then Go to Folder, paste each line, and move what you find to the Trash:
   - `~/.switchblade-studio` (settings, clipboard list, notes, snippets: everything you made in Keystack)
   - `~/Library/Caches/Switchblade`
   - `~/Library/Caches/Keystack`
   - `~/Library/Preferences/local.switchblade.studio.plist`
4. Only if you encrypted the clipboard list or saved an AI key: open Keychain Access, search for "keystack" and delete what it finds.
5. In System Settings, Privacy & Security, remove Keystack from the lists where it still stands.

Some of these may not be there. That is fine.
