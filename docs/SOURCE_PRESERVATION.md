# Source preservation

The portfolio packaging does not alter the submitted implementation.

Preserved byte-for-byte:

- `project.cpp`
- `Makefile`

Added around the original files:

- root and example documentation,
- demonstration configuration and trace files,
- generated demonstration reports,
- verification summary,
- `.gitignore`,
- SHA-256 manifest.

Excluded from the public portfolio package:

- assignment specifications and notices,
- the supplied research-paper PDF,
- grading scripts and verifier binaries,
- the original submission-packaging shell script,
- macOS metadata and editor backup files,
- the original report because it contains personal identifiers and duplicates the technical explanation now summarized in the README and design notes.

No functions, variables, comments, interfaces, algorithms, constants, formatting, or behavior in `project.cpp` were changed.
