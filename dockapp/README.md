# dockapp — `wmdoom`

Dockapp do marine do Doom para o Waymaker.

| Arquivo | Função |
|---|---|
| `wmdoom.c` | tile na Dock; clique abre o jogo; botão do meio escolhe IWAD |
| `doomface.c` | lê `STF*` + `PLAYPAL` do IWAD (ou TITLE se não houver faces) |
| `wadlib.c` | lista IWADs e title art para o preview nas Settings |
| `host/` | canvas + dock host + cmdrun (vendored; sem tree do Waymaker) |
| `faces/` | PNG de referência de todas as animações do rosto |

## Build

Precisa de **libwings** instalado (`pkg-config libwings`), ou de um tree já compilado:

```bash
cd dockapp
make                         # via pkg-config
make WINGS=/path/to/libwings # include/ + libwings.a
./wmdoom
```

Não usa o source tree do Waymaker (`apps/`).

## Uso

```bash
./wmdoom
./wmdoom --doom ../build/doom --wad ../wad/DOOM.WAD
```

- Clique esquerdo: inicia o IWAD padrão
- Clique do meio ou direito: **Settings** — aba Game com lista + preview 4:3 ao lado; Keyboard / Mouse / Video / Audio
- Preferências em `~/.doomrc`; IWAD padrão em defaults `WmDoom`

`DOOM64.WAD` aparece no seletor (preview do TITLE), mas este engine não joga Doom 64.

Variáveis: `WMDOOM`, `DOOMWADDIR`, `WMDOOM_WAD`.

## Regenerar faces PNG

```bash
make faces
# ou
make -C ../tools && ../tools/extract_doom_faces ../wad/DOOM.WAD -o faces
```
