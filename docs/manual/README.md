# User manual

- English original: `source/manual.html`. Russian: `source/manual.ru.txt`, in the
  translation pairs of the application guide (an English line, then its Russian line).
- The manual shares `docs/guide/source/print.css` and `cover.html` with the
  application guide. `Guide.kt` expands them before translation and prints with the
  same numbered headings, linked contents and two-pass Chromium printing. The manual's
  own CSS only places its pictures and page breaks.

## Printing

Requirements: Java 21 or later, Chromium on `PATH` or in `CHROME`, `pdftotext` from
Poppler. Picture review also needs `pdftoppm`.

```sh
tools/perinkpheral manual
tools/perinkpheral manual --language ru
tools/perinkpheral manual --out /tmp/perinkpheral-manual.pdf
tools/perinkpheral manual-units list
tools/perinkpheral manual-units missing ru
```

- PDFs and generated Russian HTML are ignored by git.
- Reviewed pictures live in `source/pictures/`. Printing refuses a missing picture.
- CI prints both languages; the release job attaches all documentation PDFs.

## Rebuilding pictures

Requirements: Java 21 or later, a C compiler, wasi-sdk, Python 3.9 or later, Node.js,
Blender, Playwright with Chromium, and a separate Python environment with
`tools/case/requirements.txt` (Blender's bundled Python is not used for CAD).

```sh
export CAD_PYTHON=/path/to/cad-environment/bin/python
export MANUAL_APPS=/path/to/perinkpheral-apps
export PLAYWRIGHT_MODULE=/path/to/node_modules/playwright
# Optional: BLENDER, CHROMIUM_EXECUTABLE, CC.
docs/manual/pictures.sh /tmp/manual-review-round
```

- Use a new review folder for each round. Captures, simulator state and logs go
  there.
- Before copying the final pictures beside the source, the script checks every PNG
  against the accepted dimensions and writes `picture-dimensions.json`. A size change
  stops the build.
- Renders and browser captures depend on tool and font versions. Commit only
  pictures that have been looked at.
- The PDF build and CI use the committed pictures; they never regenerate them.

Scripts:

| Script | Makes |
|---|---|
| `export_model.py` | the case assembly, from the named STEP solids, with the enclosure exporter's tessellator |
| `render_device.py` | Blender renders of the assembly in production colours; projects button centres and the USB-C opening |
| `hardware_pictures.cjs` | callouts and button outlines on the renders: dashed for a press, solid for a hold; numbers 1-4 explained in both languages. SVGs embed the original PNG bytes |
| `screen_pictures.py` | Settings and Weather screens from `tools/perinkpheral sim`, navigated with `press`. Weather answers are fictional (seed 417); other requests are refused. The response status is checked before each weather picture; each capture uses a fresh state folder |
| `capture_setup.c` | the setup screen: the setup application's drawing code with the native graphics library, real strings and fictional system information (the simulator has no `sys_info`) |
| `capture_recovery.c` | recovery's screens through its own renderer, with the release in `fixtures/release.json` |
| `web_pictures.cjs` | the device page of this checkout against a local API with public application metadata and fictional settings; outside requests fail the capture |
| `review_pictures.cjs` | PNG copies of the SVG overlays, for review only |

Native system screens come from `tools/perinkpheral preview`.

Notes on the web pictures:

- Recovery's page is decoded from `recovery/main/page.h`. It is English, so both
  editions use the English capture.
- The firmware upload picture shows a selected dummy `perinkpheral.bin`
  (`setInputFiles`). The native chooser button is clipped out; the file name and the
  Install firmware button stay. Nothing is uploaded.
- The catalog picture uses Pomodoro for Install (not preinstalled), Stocks and Weather
  for Update.
- Dialogs are captured over an opaque paper-coloured backdrop; their sizes are
  unchanged.
- The capture does not change the system language or pass browser language arguments.

## Review

After rebuilding the pictures, print both editions, then rasterize the pages and the
overlays:

```sh
pdftoppm -scale-to 1400 -png docs/manual/perinkpheral-manual.pdf /tmp/manual-review-round/manual-en
pdftoppm -scale-to 1400 -png docs/manual/perinkpheral-manual.ru.pdf /tmp/manual-review-round/manual-ru
node docs/manual/review_pictures.cjs /tmp/manual-review-round
```

Look at every page in both languages and at each picture. Automatic checks cannot tell
whether an outline, a leader line or a page break is clear.
