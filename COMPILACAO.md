# Compilação e execução

O projeto usa um único `CMakeLists.txt` na raiz do repositório (C++20). O backend gráfico padrão é o **Vulkan 1.3**; o OpenGL 3.3 Core continua disponível como alternativa (seção [Backend OpenGL](#backend-opengl-alternativo)) até ser removido.

As dependências são baixadas automaticamente pelo CMake (`FetchContent`, versões e hashes fixos) na primeira configuração, que portanto precisa de internet; elas ficam em `build/<preset>/_deps`:
- GLFW 3.4 e GLM 1.0.1;
- Vulkan-Headers, volk, vk-bootstrap e Vulkan Memory Allocator;
- glslang 16.7.0, compilado junto (cerca de um minuto a mais na primeira compilação).

O glslang compila os shaders para SPIR-V em tempo de execução e, no build, valida todos eles: os `.spv` ficam em `build/<preset>/shaders/`, e o build falha se um shader deixar de compilar. `-DBRANQUINHO_BUILD_SPIRV=OFF` desliga essa validação no build. Para usar as versões instaladas no sistema (ex.: pacotes do MSYS2, apt ou vcpkg, inclusive `glslang-dev` / `mingw-w64-ucrt-x86_64-glslang`), configure com `-DBRANQUINHO_USE_SYSTEM_DEPS=ON`.

O executável é gerado em `bin/<Config>/main.exe` (Windows) ou `bin/Linux/main` (Linux). Ao iniciar, o jogo muda o diretório de trabalho para a pasta do executável e carrega shaders de `../../src/shaders/` e recursos de `../../data/`, então ele pode ser executado de qualquer lugar, **desde que fique em `bin/<Config>/`** dentro do repositório.

Com MinGW e GCC, a biblioteca padrão C++ e o runtime do compilador são linkados estaticamente: o `main.exe` depende só de DLLs do próprio Windows e não precisa do MSYS2 no `PATH` para rodar.

Toolchains suportadas: MinGW-w64 / MSYS2 UCRT64 e MSVC 2022 (Windows) e GCC ou Clang com suporte a C++20 (Linux). macOS **não** é suportado oficialmente.

---

# Windows

## MinGW-w64 / MSYS2 UCRT64 com CMake (recomendado)

1) Instale o [MSYS2](https://www.msys2.org/) e, no terminal *MSYS2 UCRT64*, o compilador e o CMake:

```bash
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-make
```

Adicione `C:\msys64\ucrt64\bin` (ou o diretório equivalente) ao `PATH`. Outras distribuições do MinGW-w64 também funcionam, já que a GLFW é compilada a partir do código-fonte.

2) Na raiz do repositório (PowerShell), configure, compile e execute:

```powershell
cmake --preset mingw
cmake --build --preset build
.\bin\RelWithDebInfo\main.exe
```

Para a versão de depuração (com as validation layers do Vulkan, ver [Vulkan](#vulkan)):

```powershell
cmake --preset mingw-debug
cmake --build --preset build-debug
.\bin\Debug\main.exe
```

Os presets (`CMakePresets.json`) usam o gerador *MinGW Makefiles* e criam os diretórios de build em `build/vulkan` e `build/vulkan-debug`.

## Visual Studio Code

1) Instale o [VSCode](https://code.visualstudio.com/), o compilador (MSYS2/MinGW, ver acima) e o [CMake](https://cmake.org/download/).

2) Instale as extensões `ms-vscode.cpptools` e `ms-vscode.cmake-tools`.

3) Abra a pasta do repositório, escolha um preset (`mingw` ou `mingw-debug`) quando a extensão do CMake perguntar e clique no botão de *Build*/*Play* na barra inferior. O executável é gerado em `bin/RelWithDebInfo/` ou `bin/Debug/`.

Mais instruções em https://github.com/microsoft/vscode-cmake-tools/blob/main/docs/README.md

## Visual Studio 2022 (MSVC)

Em um *Developer PowerShell for VS 2022*:

```powershell
cmake -B build/msvc -S .
cmake --build build/msvc --config Release
.\bin\Release\main.exe
```

> [!NOTE]
> Os presets do repositório cobrem MinGW (Windows) e Linux. Com MSVC (gerador multi-config) o tipo de build é escolhido em `--config` (`Debug`, `Release` ou `RelWithDebInfo`) e o executável vai para `bin/<Config>/`.

## Solução de problemas

- Extraia/clone o repositório em um caminho **sem espaços** (ex.: `C:\Dev\Repos\branquinho-simulator`), pois o GCC no Windows pode falhar com espaços nos diretórios.
- Se o jogo não abrir ou travar na inicialização, atualize o driver da placa de vídeo (é necessário Vulkan 1.3, ou OpenGL 3.3 no backend alternativo). A mensagem no terminal diz qual recurso faltou.
- Se um shader for alterado, a tecla **R** o recarrega sem recompilar o C++ (os shaders são lidos de `src/shaders/` em tempo de execução).

---

# Linux

Instale as dependências (nos computadores dos laboratórios do INF elas já estão instaladas). Em um Ubuntu:

```bash
sudo apt-get install build-essential cmake libx11-dev libxrandr-dev \
                     libxinerama-dev libxcursor-dev libxi-dev libxcb1-dev libxext-dev \
                     libxrender-dev libxfixes-dev libxau-dev libxdmcp-dev \
                     libgl1-mesa-dev libvulkan1 mesa-vulkan-drivers
```

`libvulkan1` é o loader do Vulkan, e `mesa-vulkan-drivers` traz os drivers Vulkan livres (AMD/Intel); com placa NVIDIA, o driver proprietário já inclui o suporte. Para as validation layers no Debug, instale também `vulkan-validationlayers` (e `vulkan-tools` para o `vulkaninfo`).

Para a GLFW também ter suporte nativo a Wayland, instale `libwayland-dev libxkbcommon-dev wayland-protocols`. Sem o `wayland-scanner`, o CMake compila a GLFW só com X11, que também roda em sessões Wayland pelo XWayland. É preciso CMake 3.20 ou superior e um compilador com suporte a C++20 (GCC 10+ ou Clang 12+).

No Linux Mint talvez sejam necessárias também `libxxf86vm-dev` e `libgl1-mesa-dev`.

Na raiz do repositório:

```bash
cmake --preset linux                            # Configura (build/vulkan-linux)
cmake --build --preset build-linux -j           # Compila
cmake --build --preset build-linux --target run  # Executa (bin/Linux/main)
```

Para a versão de depuração, use `linux-debug` / `build-linux-debug`. O CMake recompila apenas os arquivos modificados; para limpar, use `cmake --build --preset build-linux --target clean`.

> [!NOTE]
> No Linux o `CMakeLists.txt` compila com `-Wall -Wno-unused-function`.

O VSCode funciona como no Windows: instale `ms-vscode.cpptools` e `ms-vscode.cmake-tools`, abra a pasta do repositório e use o botão de *Build*/*Play* da barra inferior, selecionando o compilador GCC quando solicitado.

---

# Vulkan

O jogo tem dois backends gráficos com a mesma camada `gfx::`, escolhidos na compilação pela opção `BRANQUINHO_GFX_BACKEND` (`Vulkan`, o padrão, ou `OpenGL`). Os presets sem prefixo (`mingw`, `linux` e as variantes `-debug`) usam o Vulkan.

- **Requisitos:**
  - GPU e driver com **Vulkan 1.3**, push constants de 256 bytes e os recursos `shaderClipDistance` e `samplerAnisotropy`. As GPUs desktop atuais de NVIDIA, AMD e Intel atendem a isso.
  - A extensão `VK_EXT_depth_clip_control` é usada para a profundidade ficar igual à do OpenGL; sem ela, a cena 3D fica cortada.
  - Para compilar não é preciso o Vulkan SDK: Vulkan-Headers, volk, vk-bootstrap, Vulkan Memory Allocator e glslang são baixados pelo CMake (versões fixas), e o loader (`vulkan-1.dll` / `libvulkan.so.1`) vem com o driver.
- **Validation layers:**
  - Ficam ligadas automaticamente nos builds **Debug** quando estão instaladas: [Vulkan SDK](https://vulkan.lunarg.com/) no Windows; `vulkan-validationlayers` (e `vulkan-tools` para o `vulkaninfo`) no Linux.
  - A variável de ambiente `BRANQUINHO_VK_VALIDATION=1` (ou `0`) força ligá-las (ou desligá-las) em qualquer build.
  - As mensagens aparecem no terminal com o prefixo `Vulkan validation:`.
- **Cache:** os shaders compilados e o cache de pipelines do driver ficam em `bin/<Config>/shader_cache/`. A pasta pode ser apagada; ela é recriada no próximo início.
- **Layers implícitas de terceiros:** programas como ReShade, OBS e overlays de GPU instalam layers implícitas. Se uma delas falhar ao carregar, o loader avisa no terminal; isso não vem do jogo.

## Backend OpenGL (alternativo)

O backend OpenGL 3.3 continua disponível para comparação e para máquinas sem Vulkan 1.3, até ser removido (ver [ROADMAP_VULKAN.md](ROADMAP_VULKAN.md)). Os presets são os mesmos com o prefixo `opengl-` (`opengl-mingw`, `opengl-mingw-debug`, `opengl-linux`, `opengl-linux-debug`, e os de build `build-opengl*`), com diretórios de build em `build/opengl*`. O executável fica em `bin/OpenGL-<Config>/main.exe` (`bin/Linux-OpenGL/main` no Linux):

```powershell
cmake --preset opengl-mingw
cmake --build --preset build-opengl
.\bin\OpenGL-RelWithDebInfo\main.exe
```

---

# macOS

Não suportado oficialmente: o jogo usa OpenGL 3.3 e, futuramente, Vulkan, e nenhum dos dois foi testado no macOS.

---

# Ferramentas offline (opcional)

Para editar o terreno (PSD) é preciso compilar `tools/terrain_psd_tool.cpp` (MSYS2 UCRT64, requer zlib) e, para regenerar postes, rotas dos patos etc., ter Python 3 com os pacotes usados em `tools/*.py` (NumPy, Pillow e, em alguns scripts, rasterio). Veja o `README.md` e [docs/TERRAIN_MASK_EDITING_TUTORIAL.md](docs/TERRAIN_MASK_EDITING_TUTORIAL.md).
