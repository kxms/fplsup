# Third-party notices

This project is licensed under GPL-3.0-only; see [`LICENSE`](LICENSE). The following upstream project is used by build and adaptation tools:

## fpSup

- Project: [ijigen/fpSup](https://github.com/ijigen/fpSup)
- License: GPL-3.0
- Copyright and attribution: retained by the fpSup authors; this project does not claim authorship of upstream code.

### Pinned source revisions

| Revision | Use in this project | Source handling |
| --- | --- | --- |
| [`6f1f564b2bdd7011f7c2c1f29c3413c14d7cd8b3`](https://github.com/ijigen/fpSup/tree/6f1f564b2bdd7011f7c2c1f29c3413c14d7cd8b3) | Shared loader and Stage 2 sources; typed menu remapper used by the display menu builder | Loader adaptations and per-file hashes are recorded in [`startup/shared/provenance.json`](startup/shared/provenance.json). The display builder checks the remapper's pinned SHA-256 before loading it. |
| [`71d36a9b2cee2f53b3646a5c1b76678f84efc78c`](https://github.com/ijigen/fpSup/tree/71d36a9b2cee2f53b3646a5c1b76678f84efc78c) | JFIT v7 import, FSFV file-view handling, LUT UI/icon helpers, Loader v4, and its home-page runtime | The fp L adapters check source hashes when they read or adapt these upstream files. |
| [`553bdb2475e9172f0c56b4fcebe0292dc2668af9`](https://github.com/ijigen/fpSup/tree/553bdb2475e9172f0c56b4fcebe0292dc2668af9) | LUT 0.1.10test, JFIT v8, and the matching COL-Share and LUT manager sources | The LUT builders verify the pinned revision and input hashes before packaging the runtime. |

The builders read the pinned helpers from a local fpSup checkout. Complete Sigma firmware images are local, hash-checked build inputs. Card preview builds contain selected UI resources and original instruction words extracted from those images. The source archive contains the builders and adapters.

Where an upstream source file is extracted into a temporary build tree or compiled into an experimental camera module, its upstream origin remains identified by the pinned revision and source hash above. The resulting fp L adaptations and this project’s source are distributed under the project license, subject to the upstream GPL terms.
