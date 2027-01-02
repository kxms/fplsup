# Offline fp L 3.02 menu preview

Run from the repository root with Python 3, Unicorn 2.1.4 and Pillow 13.
Supply your own unpacked FPL_V302_MAIN.bin and FPL_V302_DATA.bin in the same
folder. The renderer checks both hashes. On systems without the default macOS
fonts, pass --font with a local TrueType font covering the selected language.

```sh
python3 -m pip install unicorn==2.1.4 Pillow
python3 display/menu_preview/render.py ../dependencies/firmware --list
python3 display/menu_preview/render.py ../dependencies/firmware main
python3 display/menu_preview/render.py ../dependencies/firmware main --mode cine
python3 display/menu_preview/verify.py local/menu
python3 display/menu_preview/render.py ../dependencies/firmware MainB1 MainR1 MainY1 --lang en
```

Use --out to change the output directory. Each PNG has a JSON trace containing
the component order, world transforms, asset keys, colors and warnings.
The verifier expects all 13 main pages in both modes for the chosen language.
Run it without Python optimization so assertions are active.

## What runs

The offline driver runs the original page engine and its registered shape
factories. It sets LV_ShootingStyle to 0 for STILL or 2 for CINE through the
stock publish API, activates a page and requests a full 1024 × 682 redraw.
At 0xC05DB5C2 the firmware dispatches a visible component through the graphics
driver's slot +0x40. The host captures each submission before returning to the
engine. The software renderer uses current properties, the composed transform
at object +0xB4, the stock NBR icons and the selected NDB string table.
The language choice happens during software composition. Body text uses an
approximation to the Ricoh font. The tab labels and embedded button symbols
come from the original XCI bitmaps.

## Scope

The main tabs use axis-aligned rectangles, text and icons. The renderer does
not fully implement clipping, rotation, effects, scrollbars or text wrapping.
Application settings other than shooting style start at the page defaults.
Standalone overlays can have transparent areas. The 221 names include shared
components and pages that require other controllers. For example QS_STILL
returns status 3 on activation without its live state. A failed native call
stops that preview and the batch returns a nonzero exit code.

The stock preview does not run the custom loader. Neither preview uses USB,
writes to a camera or distributes firmware. The previews are for local inspection. The checks do not measure
pixel agreement with a physical display.

## Preview 15 menus and bilingual manual

Use trusted Preview 15 photo-both ZIPs from the card composer. For the examples
below, STABLE is the photo-both LUT package with Crop, Eye Focus and Camera Info, FULL also includes all
eight testing features. Neither package includes display tools. TOOLS is a
separate local three-feature output from display/build_tools_menu_candidate.py,
including its manifest. Set FW to the unpacked firmware folder and OUT to a
local output directory. Run without Python optimization.

```sh
P=display/menu_preview
for lang in zh en; do
  python3 "$P/render.py" "$FW" MainB2 MainY2 Y2_5 Y2_5_1 --lang "$lang" --out "$OUT/stock"
  python3 "$P/fp_menu.py" "$FW" "$STABLE" "$OUT/stable-$lang" --lang "$lang"
  python3 "$P/fp_menu.py" "$FW" "$FULL" "$OUT/pages-$lang" --lang "$lang"
done
python3 "$P/tools_menu.py" "$FW" "$TOOLS" "$OUT"
python3 "$P/guide/verify_assets.py" "$OUT"
python3 "$P/guide/make_guide.py" "$OUT"
# Optional, with Google Chrome and playwright-core available to Node
node "$P/guide/print.cjs" "$OUT"
```

Open fpLSup.html locally. Append #en/tools or #zh/tools to open the walkthrough.
The printer tests language switching, zoom and narrow and wide views, and
exports TOOLS-guide-{zh,en}.png and output/pdf/fpLSup-{zh,en}.pdf. Publish only the finished HTML and PDFs. Keep
the firmware, intermediate assets and traces local. Text in guide/sections.txt uses Chinese and
English fields separated by a vertical bar. Single fields are shared. Each
section starts with its id and image stems, followed by title, path, description,
steps (+), optional step headings (>), setting rows (=) and a note (!).

fp_menu.py reuses the verified loader VM in features/test_menu_page.py. It runs
module registration and menu callbacks, then passes the FT4S snapshot to a
separate stock page engine. The capture registry and file services are simulated.
Each feature starts afresh. The example changes Crop through its lists and
applies the Zoom defaults before enabling it. The LUT manager is shown only as
an entry. COLOR integration, file conversion, saved user settings and shooting
are outside this preview. pages.json records each draw trace. tools_menu.py
loads the separate display resources into the stock engine, selects TOOLS and
sets Screen Flip to 180. Yellow callouts are guide overlays. The walkthrough
uses individual page states, not a full simulation of native button navigation.
