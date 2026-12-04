# dockapp — `wmdoom`

Dockapp do marine do Doom para o Waymaker.

| Arquivo | Função |
|---|---|
| `wmdoom.c` | tile na Dock; clique abre o jogo; botão do meio escolhe IWAD |
| `doomface.c` | extrai `STF*`+`PLAYPAL` do IWAD → cache `.face` único; desenha na dock na proporção 4:3 do Doom (pixel 1,2× mais alto), com escala suave e contorno escuro |
| `wadlib.c` | lista IWADs e title art para o preview nas Settings |
| `faces/` | PNG de referência (opcional; runtime não usa) |
| `data/waymaker/dockapps/` | `wmdoom.desktop`, instalado em `share/waymaker/dockapps`: a pasta de dockapps do ecossistema Waymaker, de onde o WPrefs (Dockapps) lista os dockapps de fora do Waymaker |
| `data/icons/` | ícone `wmdoom.svg` (Cacodemon, vetorizado pixel a pixel da imagem 64×64 de `ex-doom.ico`), instalado em `hicolor/scalable`: é o que o WPrefs (Dockapps) e a Dock mostram |

Canvas, host da dock e execução de comandos vêm da API de dockapps da
libwings (`WINGs/WDockApp.h`, `WINGs/WCanvas.h`, `WINGs/WCmdRun.h`).

Cache por IWAD: `~/.cache/wmdoom/<nome>-<mtime>-<size>.face` (paleta + frames 8-bit).
Trocar o WAD regenera o cache automaticamente.

## Build

Precisa de **libwings** instalado (`pkg-config libwings`), ou de um tree já compilado:

```bash
cd dockapp
make                         # via pkg-config
make WINGS=/path/to/libwings # include/ + libwings.a
./wmdoom
```

Não usa o source tree do Waymaker (`apps/`): só a libwings.

## Uso

```bash
./wmdoom
./wmdoom --doom ../build/doom --wad ../wad/DOOM.WAD
```

- Clique esquerdo: inicia o IWAD padrão
- Clique do meio ou direito: **Settings** — aba Game com lista + preview 4:3 ao lado; Keyboard / Mouse / Video / Audio
- Preferências em `~/.doomrc`; IWAD padrão em defaults `WmDoom`
- Na primeira vez o padrão é o DOOM (depois DOOM2, Freedoom...); sem nenhum IWAD o dockapp
  vem para a Dock mesmo assim, com um anel vermelho no lugar do rosto: o clique abre as Settings
- IWADs procurados também em `~/.local/share/doom`, `$XDG_DATA_DIRS/doom`, `/usr/share/doom`,
  `/usr/share/games/doom` e `/usr/pkg/share/doom`, além do `share/doom` da instalação

`DOOM64.WAD` aparece no seletor (preview do TITLE), mas este engine não joga Doom 64.

Variáveis: `WMDOOM`, `DOOMWADDIR`, `WMDOOM_WAD`.

## Regenerar faces PNG

```bash
make faces
# ou
make -C ../tools && ../tools/extract_doom_faces ../wad/DOOM.WAD -o faces
```
