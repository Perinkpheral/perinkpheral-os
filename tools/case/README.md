# Case print files

`export_3mf.py` reads the named solids of the case STEP and writes the seven print
files and their ZIP. It needs neither Fusion nor a slicer.

## Export

Python 3.12 in a virtual environment, from the repository root:

```sh
python3.12 -m venv build/case-venv
build/case-venv/bin/python -m pip install -r tools/case/requirements.txt
build/case-venv/bin/python tools/case/export_3mf.py \
    hardware/step/rev1/perinkpheral.step --out hardware/step/rev1
```

On Windows the environment's Python is `build/case-venv/Scripts/python`.

## Input

- The STEP keeps the body names and assembly coordinates of the case model.
- The exporter expects 27 solids: 12 letters in `Logo` and 15 other bodies. An unknown
  or missing part is an error.

## Output

- Every object starts at Z=0; neighbouring objects are 5 mm apart.
- Orientation: the frame face down, the back panel outer side down, the base cover top
  down, the bottom bottom down, the bracket flange down, the button caps face down. The
  surface a finger touches is the first layer.
- The six optional TPU feet are in a separate file, washer down.
- The files hold millimetre geometry and grouping, without printer, filament or
  slicing profiles.
- Each 3MF records the SHA-256 of its source STEP; CI uses it to detect stale exports.
- ZIP entries have fixed timestamps: repeated exports with the same CAD dependency are
  identical.

## Frame and lettering

- The frame and the logo share one placement and are two parts of one object.
- `Metadata/model_settings.config` names the parts for slicers of the Bambu Studio
  family: `Frame` on filament 1, `Logo` on filament 2. Such a slicer reads it only
  from a file that claims to come from one, so the model says
  `Application: BambuStudio-...`. Other slicers ignore both.
- Keep the lettering a part of the frame's object. As an object of its own it gets
  its own elephant-foot compensation, and a gap of about a nozzle opens around each
  letter (Bambu Studio 2.9, compensation 0.15 mm: 28 mm2 of the lettering's first
  layer uncovered, against 7).

## Meshing

- OCCT meshes the original surfaces with an absolute linear deflection of 0.001 mm
  and an angular deflection of 2 degrees, without decimation.
- Closed edges, winding, triangle areas and volume are checked before output. The
  mesh volume agrees with the STEP volume within 0.1%.
- When OCCT cannot mesh an analytic seam, a pristine copy is converted to exact
  rational NURBS; validity, volume and bounds are checked again before meshing.

## Tests

```sh
build/case-venv/bin/python -m unittest discover -s tools/case -p 'test_*.py'
```

The tests use the real revision's STEP and the committed meshes. They compare
geometry, orientation, quantity and registration, not triangle order, which differs
between operating systems.
