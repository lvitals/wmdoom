Doom status-bar face patches extracted from wad/DOOM.WAD (STF* lumps).

These PNGs are an optional reference dump only. At runtime wmdoom extracts
faces from the selected IWAD into ~/.cache/wmdoom/*.face (one packed file
per WAD: shared palette + 8-bit frames).

Regenerate PNGs:
  make -C dockapp faces
  make -C tools && tools/extract_doom_faces wad/DOOM.WAD -o dockapp/faces
