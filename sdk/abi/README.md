# Frozen application contracts

ABI 3 is frozen from firmware 0.2.0. Perinkpheral OS supports the set `{3}`. ABI 2 has
no adapter: its packages receive "Update the app." and must be rebuilt.

## Files

- `3.txt` - the recorded contract: import and export names and wasm types, import
  privileges, constants and function macros, introduction stamps, and struct sizes,
  alignments, field types, sizes and offsets. Sizes are measured for wasm32 C11,
  independently of the computer's pointer width.
- `3/fixtures.txt` - SHA-256 of every frozen package input, translations and saved
  state included.
- `3/` - packages built once for this generation. Tests never rebuild them.

## Commands

- `WASI_SDK_PATH=<wasi-sdk> tools/perinkpheral contract snapshot` creates or extends
  `3.txt` and `3/fixtures.txt`.
- `tools/perinkpheral contract check` requires exact agreement with both files and
  rejects unrecorded entries. It runs with the host tests and in CI.
- Every application build also checks the module's actual wasm types against the
  contract.
- `contract snapshot --unfrozen` is closed and must not be used.

## What may change

- Recorded entries do not change. Changing an existing signature or meaning requires
  another ABI.
- Allowed, recorded with `contract snapshot`:
  - additions, each with a `HOST_SINCE_<name>` stamp;
  - increases of the limits in `ContractSnapshot.growableLimits`;
  - icon IDs appended contiguously, increasing `HOST_ICON_COUNT`;
  - fields appended to `host_answer_info_t` after its unchanged prefix, with its
    alignment kept.
- A new fixed layout needs a new type and call.

## Firmware minimum

- The ABI 3 firmware floor is 0.2.0 (`HOST_ABI_3_FIRMWARE_FIRST`). Every call and
  manifest feature that existed before the freeze belongs to the floor.
- A package's minimum is the greatest of the floor, the stamps of the imports and
  exports it uses, the stamps of recognized manifest features and an explicit
  manifest minimum.
- Behaviour that the build cannot detect, such as reliance on an increased limit,
  requires an explicit minimum.

## Frozen packages

- **Probe** runs the drawing, buffer, timer, time, storage, data and trap checks of
  the current probe. Delivery tests use its module and manifest, including its
  installation and trapping update handlers.
- **Hello** restores `presses.bin` (four little-endian bytes holding 42), handles one
  press and saves 43. The file is the fixture of the `presses` KV key, not an
  application data file.
- **Settings** is a frozen system application. Host tests load its English and
  Russian string tables and compare the frames. Its manifest translations are package
  inputs too.

Do not rebuild or overwrite these inputs when the SDK changes; add new fixtures for new
features.
