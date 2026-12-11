# Branquinho: Rota do Vale

Simulador do ônibus circular da UFRGS ("Branquinho"), desenvolvido como trabalho final da disciplina INF01047 (Computação Gráfica e Visualização I - UFRGS).

O projeto foi baseado no template oficial da disciplina, [cgvis-inf-ufrgs/cgvis-base-trabalho-final](https://github.com/cgvis-inf-ufrgs/cgvis-base-trabalho-final).

## Estrutura do repositório

- `src/`, `include/`: código-fonte C++; shaders GLSL em `src/shaders/` (lidos em tempo de execução).
- `lib/`: bibliotecas pré-compiladas da GLFW para cada toolchain.
- `data/`: modelos, texturas, sons e dados do terreno.
- `tools/`: scripts e ferramentas offline (terreno, postes, rotas dos patos).
- `docs/`: guias técnicos, notas e o enunciado do trabalho.
- `images/spec/`: imagens referenciadas pela `SPEC.md` (local exigido pelo template da disciplina).

## Compilação e execução

Com MSYS2 UCRT64 (ou MinGW-w64) e CMake:

```powershell
cmake --preset opengl-mingw
cmake --build --preset build-opengl
.\bin\RelWithDebInfo\main.exe
```

Para a versão de depuração, use os presets `opengl-mingw-debug` / `build-opengl-debug` (executável em `bin/Debug/`). O jogo ajusta o diretório de trabalho para a pasta do executável e carrega os shaders de `../../src/shaders` e os recursos de `../../data`, então pode ser iniciado de qualquer lugar. Mais opções de compilação em [COMPILACAO.md](COMPILACAO.md).

## Edição Manual de Terreno (`terreno_editavel.psd`)

Os arquivos `data/terrain/terreno_editavel.psd` e `*.exe` ficam no `.gitignore` por conta do tamanho do PSD. Por isso, **o jogo não executa a ferramenta de PSD automaticamente**: ele carrega diretamente os splatmaps versionados (`data/terrain/splatmap_0.png` e `data/terrain/splatmap_1.png`) e as árvores (`data/terrain/trees.txt`).

Para editar as máscaras de asfalto e materiais manualmente (Affinity Photo / editor com suporte a PSD multicamadas):

1. **Se ainda não tiver o executável ou o PSD gerado localmente**, compile a ferramenta (MSYS2 UCRT64) e gere o PSD a partir dos splatmaps atuais:
   ```powershell
   g++ -O3 -Wall -static tools/terrain_psd_tool.cpp -Iinclude -lz -o tools/terrain_psd_tool.exe
   .\tools\terrain_psd_tool.exe --init
   ```
   *(Atenção: `--init` recria `data/terrain/terreno_editavel.psd` a partir dos splatmaps salvos; não rode se tiver edições não aplicadas no PSD.)*

2. **Edite `data/terrain/terreno_editavel.psd`** (`2048x2048`) e exporte sobrescrevendo o próprio `.psd` mantendo todas as camadas de material (`0_Asfalto_Principal` a `3_Grama_Base`) visíveis com `100%` de opacidade.

3. **Aplique manualmente as alterações** nos splatmaps antes de abrir o jogo:
   ```powershell
   .\tools\terrain_psd_tool.exe --apply
   ```
   Isso atualiza `data/terrain/splatmap_0.png` e `data/terrain/splatmap_1.png` sem apagar ou alterar `data/terrain/trees.txt`.

Mais detalhes passo a passo estão em [docs/TERRAIN_MASK_EDITING_TUTORIAL.md](docs/TERRAIN_MASK_EDITING_TUTORIAL.md) e [docs/TERRAIN_TECHNICAL_REFERENCE.md](docs/TERRAIN_TECHNICAL_REFERENCE.md).
