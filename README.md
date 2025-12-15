# Executable Manager

Small utility to scan, list, search, add and remove Linux desktop entries (`.desktop` files).

## What this project does
- Scans standard XDG application directories (e.g. `~/.local/share/applications`, `/usr/share/applications`) and builds an in-memory list of discovered `.desktop` files.
- Parses `Name=` and `Exec=` fields from `.desktop` files and exposes a simple CLI to search and list entries.
- Adds new `.desktop` files for arbitrary executables with optional icon/name support and avoids creating duplicates for the same `Exec`.
- Removes `.desktop` files by index when requested.

## Files
- `main.c` — program source.
- `Makefile` — simple build/run helpers (if present).
- `README.md` — this file.


## Requirements
- A POSIX-like system (Linux).
- `gcc` or compatible C compiler.
- Standard C library (no external dependencies).

## Build
Run:
```bash
gcc -Wall -Wextra -o main main.c
```

Or use the provided `Makefile` if available:
```bash
make build
```

## Usage

- List all entries:
```bash
./main -a
```

- Search entries (case-insensitive):
```bash
./main -s=phpstorm
```

- Insert a new `.desktop` for an executable; optional ICON and NAME using `|` separators. Example:
```bash
./main -i="/path/to/executable|/path/to/icon.svg|My App"
```
If `ICON` is omitted the program will look for `.svg` (preferred) or `.png` in the same directory as the executable.

- Delete an entry by its numeric id (shown by `-a` or search results):
```bash
./main -d=7
```

## Notes
- The program sanitizes `Exec=` values when comparing to avoid duplicates caused by desktop-file field codes like `%U` or `%f`.
- When creating a `.desktop` file the icon (if found) is written as an absolute path in the `Icon=` field. For better desktop theme integration, consider copying the icon into `~/.local/share/icons/hicolor/...` and using the icon name instead.

## Contributing
- This is a small personal utility; feel free to open issues or submit improvements. Typical additions might include: better localization handling (`Name[xx]=`), improved icon/theme handling, or a `--run ID` feature to launch entries.

## License
- MIT-style: feel free to reuse and modify.
