Doom status-bar face patches extracted from wad/DOOM.WAD (STF* lumps).

Regenerate from the repo root or dockapp/:
  make -C dockapp faces
  make -C tools && tools/extract_doom_faces wad/DOOM.WAD -o dockapp/faces

wmdoom loads faces live from the IWAD; these PNGs are a reference dump.
