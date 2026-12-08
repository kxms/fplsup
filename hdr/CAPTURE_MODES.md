# Ultra HDR still capture modes

Use the existing PR #2 gain calculation, JPEG muxer, and JPEG-based image indexing. The two capture modes differ in the factory file plan, not the HDR rendering.

| Selection | Factory still capture format | Final files |
| --- | --- | --- |
| HDR | JPEG Fine with an in-memory sensor source | `SDIMxxxx.JPG` (Ultra HDR) |
| DNG+H | DNG + JPEG Fine | `SDIMxxxx.JPG` (Ultra HDR), `SDIMxxxx.DNG` (factory RAW) |

## Cache and ownership

For a custom HDR selection, bind the gain calculation to the same exposure as the factory JPEG. Capture the mode per shot, so changes in the menu during saving affect only subsequent exposures. Leave the other factory choices available with their ordinary save behavior. Add menu entries only once both file plans work.

Reuse the stock in-memory source while the factory image pipeline owns it. Run the existing Bayer sampling during image processing and keep the resulting private 2384 × 1584 uint16 grid, approximately 7.55 MB, until that shot's SDR image arrives. The full Bayer frame is not retained by the HDR job. A pending JPEG writer must pair with the same capture identity, not the most recent pointer or shot. On a failed HDR calculation the factory JPEG remains a valid fallback, and the status must report that this shot was SDR.

In HDR mode, the selected factory file plan must have no DNG encode or write job. Never encode a temporary DNG and delete it to implement this mode. In HDR + DNG, only the factory DNG is written; the HDR calculation uses the same in-memory inputs as in HDR mode.

## Existing evidence

- The current PR has already delivered an Ultra HDR JPEG together with its original DNG in DNG + JPEG capture. The stored DNG is not an input to its gain calculation.
- Earlier v188 physical records show that factory JPEG-only capture does allocate a Bayer-sized buffer and frees it before file creation. The verified JPEG-only sample was taken at medium resolution. The DNG + JPEG sample in that run used a full-size RAW buffer and wrote about 68 MB of DNG in 0.87 seconds. This is a single historical write measurement, not a prediction of the savings for the current scene.
- v189 continued past the lifetime check. `SDIM4440.JPG` was a 4768 × 3168 JPEG-only shot, with a 298 × 198 RAW12 grid captured from memory in 136 ms, with zero DNG reads and 32/32 independent probes matching. That grid and the stock JPEG also produced a decodable Ultra HDR prototype on the host. Final Ultra HDR creation and catalogue visibility were not verified on camera in that experiment.
- v190 `SDIM4441` compared a cached 59,004-sample RAW14 grid against its saved DNG. All 59,004 samples matched. This established cache fidelity for DNG + JPEG at the sampled positions; it is not the JPEG-only result.
- `SDIM6382.JPG` establishes that the unmodified PR #2 module can take the 61 MP JPEG Fine path, sample a same-capture RAW12 buffer and write a single Ultra HDR JPEG on camera. USB reported one JPEG writer call and one HDR mux, with a full-frame 9520 × 6328 source and 7,552,512 bytes of grid workspace. SD inspection found no same-stem DNG. ImageIO and Core Image verified a 2384 × 1584 embedded gain image. The sample's gain-map maximum was +1.578 EV. This verifies the single-shot file path; it does not establish equivalence of RAW12 and RAW14 highlight rendering.

## Menu integration checks

Use the proven JPEG Fine path for HDR and the existing DNG + JPEG path for HDR + DNG. Gate HDR per exposure so that selecting an ordinary factory JPEG format restores ordinary SDR capture. Verify the two file sets, normal playback and the menu switch back. A paired highlight chart still has value if RAW12 quality is in question; no further buffer lifetime probe is needed for basic routing.

`capture_modes.c` implements the quality selection and readback. `DNG+H` and `HDR` are the last two rows, in that order. The menu adapter supplies the verified factory IDs for JPEG Fine and DNG + JPEG. The normal factory rows resolve to SDR, even when one has the same factory ID as the current HDR selection. The image pipeline latches the route once for each exposure using its actual factory setting.

The old seven-choice UI used a different runtime and set both HDR rows to DNG + JPEG. The opt-in `FPL_HDR_QUALITY_MODES` build now latches the menu route in the original HDR still callback. It keeps the factory save path when the shot's quality is unavailable or mismatched. Enabling this build requires a provider for the actual capture request quality.

### Compatibility of the earlier menu resources

- The old serialized components and the current fp L UI schema have the same 18 component names and the same ordered field names and types. The corrected Main/QS layout is a usable donor; the early v0.17.1 build had seven visible rows but only five valid cursor positions.
- The old 176,592-byte pool retains the 176,152-byte factory string prefix. Its first extension at offset 176,152 is `05`. The current Tools/LUT builder reserves that location for `LUT` when sharing the COLOR resources. The old pool cannot replace the current shared pool. Preserve the occupied prefix, append the HDR strings, and remap typed references across Main, QS Common, QS STILL and the STILL view banner.
- The GUI owner installs and restores the four pages with the shared Tools and LUT string pool.

`rebase_quality_pages.py` performs the offline merge. Feed it the seven-choice Main and live-view resource directory, the archived QS pages with one overlay per tile via `--qs-donor`, and the current Tools `ui-strings.resource` with its LUT reserve. Use a donor whose string pool is a prefix of the Main/live-view pool. It preserves the existing Tools pool and verifies the QS group, event, frame and image track for each tile. The optional local MAIN and page index inputs produce guarded edits for the current `color_page_edit` interface. The edits must reconstruct each replacement page byte for byte. Keep generated camera resources out of the source branch.

The local all-Tools candidate keeps all 180,476 bytes of its existing pool and appends 396 bytes. The four rebuilt pages passed the existing semantic and seven-choice cursor checks. The current menu lifecycle accepts the extended pool and has a same-owner start/stop interface for the four pages. The page batch checks the resources before installation and restores them in reverse order before Tools releases the pool.

The host resource checks also passed with a fixture that filled the entire existing LUT reserve. Both HDR labels resolve on Main, QS Common, QS STILL and the STILL view banner. Main has seven independent selection paths, and the private QS cursor has seven positions. The original five-position cursor used elsewhere is byte-identical.

The menu installer has a shared Main/QS quality subscription for the private variable `MV_fpL_HDRQuality`. It syncs the initial row before the pages are opened and restores the pages before removing that subscription. A refused selection restores the canonical row. The HDR callback records the actual factory quality and resolved HDR mode for each shot. If quality is missing, mismatched, or the menu selection changes during the read, the exposure follows the factory path. Read the quality diagnostic after each shot has finished saving.

The current menu owner now exposes a GUI-side adapter for `ST_ImageQuality`. It reuses the native app-variable publish and dispatch methods, honors the `EXCL_ImageQuality` control, and verifies the registered descriptor before publishing the shared Main/QS row. The three method signatures match the pinned fp L 3.02 image. The adapter reads the GUI setting on its owner thread.

The card candidate allocates one arena for Main, QS Common, QS STILL and the live-view banner through the resident's native allocator. The GUI owner checks the current and held layouts, the cache and tree references before using the native cache release and unload methods. Main and QS become usable as soon as their own pages are installed. The live-view label is attempted at the same GUI idle point and waits only if its page is still in use. The USB menu report identifies the page and phase when installation is deferred or fails. Stop clears the menu selection, restores the pages, then releases the allocation.

The stock file pipeline copies the quality enum from its capture settings at `+0x30` into the save frame at `+0x0c`. The original still file creator uses the frame field to choose whether it builds the DNG and JPEG outputs. The original metadata translation table independently gives enum 0 as DNG + JPEG Fine (tag 0x12), enum 1 as DNG (0x10), and enum 2 as JPEG Fine (0x02). The optional display composition uses the verified enum values. Run `python3 hdr/audit_capture_quality.py MAIN DATA` on the pinned local images to check the evidence.

Five native still scopes pass both the frame's source descriptor at `+0x10` and its JPEG owner at `+0x138`. The optional HDR module uses these existing scope calls to identify the frame and read that frame's actual file plan. The pending frame is consumed by the still callback on the same native task. The Bayer request must agree with the frame's source view and the 61 MP geometry. The encoder must belong to the frame's JPEG owner, and the primary JPEG writer must still name the same frame and carry the same file plan. Other paths use the factory save. No new observer site is required.

Five archived JPG saves match their registered main JPEG by the final scatter segment at encoded address +2 and length −2. The encoder module now requires this pair before adding the gain map. The addresses are reused across shots, so the segment comparison accompanies the frame and owner checks. Pass the archived decoded reports with `--camera-log` to verify this evidence alongside the static audit.

The card build places `quality-pages.hqr` and the HDR image pack in a read-only section of the resident image. The display module retains the extended string pool and reads the guarded edits from that section. QS and live view reference the new labels through their native image tracks. The GUI owner loads the four images once, and their resident backing remains available if the display module is stopped. The resident also owns the atomic mode and factory quality value shared between the display and HDR components. The capture callback reads it against the verified save frame and latches it for that exposure.

Build the display component with `--hdr-menu-assets` and `--hdr-menu-main`, and build HDR with `hdr/build_hdr_plugin.py --quality-modes`. Build the four images with `hdr/build_quality_icons.py` using the pinned fpSup UI tools. Pass the modules, `--hdr-menu-asset` and `--hdr-menu-icons` to `usb/build_card.py`. The card manifest records the resources and both module hashes. The live-view label can wait for a native page refresh.

The display settings worker saves a confirmed HDR or DNG+H choice in a small versioned
SD record, `FPLHDR.CFG`. The ordinary quality choices save the stock value. At boot the
GUI restores the saved HDR row only when the original camera setting has the corresponding
file plan. The record is separate from the existing custom-display settings and LUT files.

## Lens distortion alignment

Add `--geometry-diagnostic` to the HDR quality-mode build to align the Bayer
grid before gain calculation. The module consumes the two lens correction tables
from the original JPEG pipeline for that exposure. This option supports both
61 MP Fine modes and keeps their existing file plans. Read the completed
exposure report with `python3 usb/modules.py --hdr-geometry`.

## HDR Strength

On cards built with `--hdr-fpsup-menu`, open **SYSTEM → fpSup → HDR Strength**
and choose **Mild**, **Bright**, or **Strong**. Mild is the original rendering.
Both HDR and DNG+H read the selection at the start of each 61 MP Fine shot.
The setting is stored on the card independently of the selected image quality.
The gain map uses the same quantization and filtering for all three choices.
Scene brightness still limits the gain represented by the map.

## Hardware verification

Use 61 MP (9.5K, 3:2) and JPEG Fine for both HDR selections. Select single HDR from Main, check that QS agrees, and shoot once. Confirm a single Ultra HDR JPEG with a 2384 × 1584 gain map and a same-shot capture quality diagnostic. Select DNG+H from QS, check Main, and shoot once. Confirm the Ultra HDR JPEG and a same-stem factory DNG. With the same card, verify that COLOR opens and the selected LUT remains active.

## JPEG compatibility follow-up

The current HDR capture mode is limited to 61 MP Fine. The remaining resolutions, JPEG quality levels and feature combinations need separate verification. Compare the image and embedded map dimensions at 6.2K and 4.8K before enabling them. Check each file for a decodable gain map, matched highlight geometry and the expected file count. Keep normal camera size and compression controls intact. The 2384 × 1584 requirement applies to 61 MP; the original algorithm derives the grid from the actual image size in other modes.
