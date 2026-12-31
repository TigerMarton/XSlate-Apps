# Daybook Web UI

Browser companion for **Daybook 2.3** on XSlate. Opens from the Plugins page and edits the same files the
app keeps on the card (`/.crosspoint/app-data/daybook/`), so the device and the page always show one set of data.

- Month and Upcoming views, To-Do lists.
- Events: all day or timed, multi-day, repeats (daily to yearly, every N, until) and **picked days**.
- Tasks: due day, star, list, repeats incl. **picked days**; ticking a repeating task leaves the next one, as on the device.
- Lists can be reordered: the ← / → buttons next to Rename move the open list one place left or right. The app shows the same order (Lists > Edit > Move up / Move down).
- Delete asks **All of it / This + future** for repeating events. Every delete has Undo.
- **Select** button (Month day panel, Upcoming, Tasks): tick several items, then **Done / Undone / Delete / Move**. In Month and Upcoming, Move asks for a day (a repeating event moves as a whole series, a task gets that due day); in Tasks, Move asks for another list, and **Del done** deletes every done task in the list (asks first). Delete asks first. Deleting a whole list asks first too. Everything has Undo.
- Shared items show **@name** (who sent them over nearby).
- **Backup** button: download everything (events, tasks, lists, settings) as one **.ics** file, or restore from one. The events and tasks are real calendar entries, so any calendar app can open the file; the exact Daybook records ride along inside it, so a restore brings back everything (repeats, picked days, lists, stars, @names, settings). Only a .ics made by Daybook's Backup can be restored; one from another calendar is refused. Older .txt backups still restore. Restore asks first, shows both counts and has Undo. It offers two ways: **Merge** keeps everything on the card and only adds what the backup has and the card lacks (same title and day, or same task title, list and due day, counts as already there; lists match by name), or **Replace all** deletes everything first and restores the backup. The app's Settings > Restore backup has the same two choices. The app's own Settings has "Backup now" / "Restore backup" (kept on the card).
- **Sleep image** button: pick a picture, it is cropped to the 480x800 screen, dithered to the four grays, and today's agenda is drawn onto it (size Small / Normal / Large, top or bottom, light or dark panel, tomorrow on or off, brightness and contrast). It is saved as `/sleep.bmp` (a 2-bit BMP, 96 KB); on the device set **Settings > Sleep screen > Custom**. The picture and card settings are kept in the app's folder, so a later Save needs no new pick. The text is part of the picture: it shows the time it was made ("as of") and only changes when the page saves again. "Keep it current" saves again when the page opens and after each change made here. If the card already has a `/sleep.bmp` that Daybook did not make, it asks before replacing it.
- A calendar locked by an older Daybook (the 2-digit number) is opened once and written back plain: Daybook 2.0 has no lock.

Every change re-reads the card first and writes one file back; a failed read never turns into a write.
