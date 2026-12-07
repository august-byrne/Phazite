# src/services

What the app keeps outside any project, compiled into `phazite_core`. Services may use `src/model/`; the model never
uses them ([docs/architecture.md](../../docs/architecture.md)).

| File | What it holds |
|---|---|
| `Settings.*` | Phazite's settings (the `phazite*` keys): every key in one list, with its default, when it is saved, and a number's range or a choice's words, outside which a value in the file reads as the default. |
| `RecentProjects.*` | The recent projects. |
| `Library.*` | The browser's library: sounds and presets, search and the filters' counts (both on a thread of their own as the browser asks), their tags and keys from their names, folders and loop data (the loop data read once by its index and kept beside the settings, in `Library facts.txt`, and the index itself kept there too, in `Library index.bin`, which a start searches before its walk ends), favorites and collections kept by file (and told where a file Phazite renamed went), and the presets' folders (Phazite's own presets, next to the app, and the user's), which it lists as one where the browser shows them so. |
| `BrowserModel.*` | What the browser shows of the library, without its window: the places, what each holds, the presets under each device, the containers' rows and Track Presets (`PresetShelf`, Phazite's and the user's as one), Other Presets (the user's of no device listed), search results, the filters and what each offers, and the rows' texts. |
| `Download.*` | One download, as the sound pack and the update check make theirs: over HTTPS only, redirects followed to HTTPS only, into a temporary file beside the file it is for, stopped past a size cap, hashed with SHA-256 as it arrives, cancellable from another thread. |
| `SoundPack.*` | The Phazite Sounds download, pinned by its release's address, size and SHA-256 (`SoundPack::getPinnedRelease()`). |
| `Catalogue.*` | The catalogue of free plug-ins Phazite offers to install ([docs/design/catalogue.md](../../docs/design/catalogue.md)): the list that ships beside the app (`resources/catalogue/catalogue.json`), read as anyone's file is, every field judged (`readCatalogue()`), an entry that breaks a rule left out and counted; and its rules (`isCatalogueId()`, `isArchiveAddress()`, `readArchivePath()`...), which what is installed is read by too. |
| `CatalogueInstalls.*` | The catalogue's installs (`PluginInstalls`), one at a time on a thread of its own: an entry's archive downloaded, checked against its size and SHA-256, unpacked by a reader that trusts nothing in the zip (`unpackArchive()`; `checkArchive()` judges the names alone) into `Documents/Phazite/Plug-ins/<id>`, all or nothing, with the `installed.json` that alone says what is installed; the plug-ins scanned in a helper; Remove to the recycle bin, and Update, the new version then the old one gone, in one action. |
| `Updates.*` | The update check: the latest of Phazite's GitHub releases, asked only when the user asks or has turned on the check as Phazite opens, and its installer taken only from those releases, over HTTPS, checked by its size and SHA-256, and again before it starts. |
