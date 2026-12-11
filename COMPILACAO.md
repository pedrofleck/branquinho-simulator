# Compilação e execução

O projeto usa um único `CMakeLists.txt` na raiz do repositório (OpenGL 3.3 Core, GLFW pré-compilada em `lib/`). O executável é gerado em `bin/<Config>/main.exe` (Windows) ou `bin/Linux/main` (Linux). Ao iniciar, o jogo muda o diretório de trabalho para a pasta do executável e carrega shaders de `../../src/shaders/` e recursos de `../../data/`, então ele pode ser executado de qualquer lugar, **desde que fique em `bin/<Config>/`** dentro do repositório.

Toolchains suportadas: MinGW-w64 / MSYS2 UCRT64 e MSVC 2022 (Windows) e GCC (Linux). macOS **não** é suportado (não há GLFW pré-compilada para macOS em `lib/`).

---

# Windows

## MinGW-w64 / MSYS2 UCRT64 com CMake (recomendado)

1) Instale o [MSYS2](https://www.msys2.org/) e, no terminal *MSYS2 UCRT64*, o compilador e o CMake:

```bash
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-make
```

Adicione `C:\msys64\ucrt64\bin` (ou o diretório equivalente) ao `PATH`. Também funcionam o MinGW-w64 64-bit (`lib/mingw-64`) e 32-bit (`lib/mingw-32`): o `CMakeLists.txt` detecta a libc do compilador e escolhe a `libglfw3.a` correspondente.

2) Na raiz do repositório (PowerShell), configure, compile e execute:

```powershell
cmake --preset opengl-mingw
cmake --build --preset build-opengl
.\bin\RelWithDebInfo\main.exe
```

Para a versão de depuração:

```powershell
cmake --preset opengl-mingw-debug
cmake --build --preset build-opengl-debug
.\bin\Debug\main.exe
```

Os presets (`CMakePresets.json`) usam o gerador *MinGW Makefiles* e criam os diretórios de build em `build/opengl` e `build/opengl-debug`.

## Visual Studio Code

1) Instale o [VSCode](https://code.visualstudio.com/), o compilador (MSYS2/MinGW, ver acima) e o [CMake](https://cmake.org/download/).

2) Instale as extensões `ms-vscode.cpptools` e `ms-vscode.cmake-tools`.

3) Abra a pasta do repositório, escolha um preset (`opengl-mingw` ou `opengl-mingw-debug`) quando a extensão do CMake perguntar e clique no botão de *Build*/*Play* na barra inferior. O executável é gerado em `bin/RelWithDebInfo/` ou `bin/Debug/`.

Mais instruções em https://github.com/microsoft/vscode-cmake-tools/blob/main/docs/README.md

## Visual Studio 2022 (MSVC)

O `CMakeLists.txt` usa `lib/vc2022/glfw3.lib` quando o compilador é MSVC. Em um *Developer PowerShell for VS 2022*:

```powershell
cmake -B build/msvc -S .
cmake --build build/msvc --config Release
.\bin\Release\main.exe
```

> [!NOTE]
> Os presets do repositório só cobrem MinGW. Com MSVC (gerador multi-config) o tipo de build é escolhido em `--config` (`Debug`, `Release` ou `RelWithDebInfo`) e o executável vai para `bin/<Config>/`.

## Solução de problemas

- Extraia/clone o repositório em um caminho **sem espaços** (ex.: `C:\Dev\Repos\branquinho-simulator`), pois o GCC no Windows pode falhar com espaços nos diretórios.
- Se o jogo não abrir ou travar na inicialização, atualize o driver da placa de vídeo (é necessário OpenGL 3.3 ou superior).
- Se um shader for alterado, a tecla **R** o recarrega sem recompilar o C++ (os shaders são lidos de `src/shaders/` em tempo de execução).

---

# Linux

Instale as dependências (nos computadores dos laboratórios do INF elas já estão instaladas). Em um Ubuntu:

```bash
sudo apt-get install build-essential cmake libx11-dev libxrandr-dev \
                     libxinerama-dev libxcursor-dev libxcb1-dev libxext-dev \
                     libxrender-dev libxfixes-dev libxau-dev libxdmcp-dev \
                     libgl1-mesa-dev
```

No Linux Mint talvez sejam necessárias também `libxxf86vm-dev` e `libgl1-mesa-dev`.

Na raiz do repositório:

```bash
cmake -B build -S .          # Cria e configura o diretório de build
cmake --build build          # Compila
cmake --build build -- run   # Executa (bin/Linux/main)
```

O CMake recompila apenas os arquivos modificados. Para limpar e recompilar:

```bash
cmake --build build -- clean
cmake --build build -- run
```

> [!NOTE]
> No Linux o `CMakeLists.txt` usa `lib/linux/libglfw3.a` e `-Wall -Wno-unused-function`. Não há `Makefile` nem preset de `workflow`: use os comandos `cmake` acima.

O VSCode funciona como no Windows: instale `ms-vscode.cpptools` e `ms-vscode.cmake-tools`, abra a pasta do repositório e use o botão de *Build*/*Play* da barra inferior, selecionando o compilador GCC quando solicitado.

---

# macOS

Não suportado: o repositório não inclui a GLFW pré-compilada para macOS e o `CMakeLists.txt` só trata Windows (MinGW/MSVC) e Linux.

---

# Ferramentas offline (opcional)

Para editar o terreno (PSD) é preciso compilar `tools/terrain_psd_tool.cpp` (MSYS2 UCRT64, requer zlib) e, para regenerar postes, rotas dos patos etc., ter Python 3 com os pacotes usados em `tools/*.py` (NumPy, Pillow e, em alguns scripts, rasterio). Veja o `README.md` e [docs/TERRAIN_MASK_EDITING_TUTORIAL.md](docs/TERRAIN_MASK_EDITING_TUTORIAL.md).
