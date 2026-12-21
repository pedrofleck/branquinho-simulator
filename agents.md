# Diretrizes de Desenvolvimento para Agentes (AGENTS.MD)

Contexto do projeto: Simulador do ônibus circular da UFRGS ("Branquinho") desenvolvido como trabalho final da disciplina INF01047 (Computação Gráfica e Visualização I - UFRGS). O trabalho já foi entregue; o projeto agora evolui como jogo independente, seguindo o [ROADMAP_VULKAN.md](ROADMAP_VULKAN.md). As restrições acadêmicas (álgebra linear só em `matrices.h`, colisões isoladas em `collisions.cpp`, `Correcao_KeyCallback`) não valem mais.

---

## 1. Diretrizes Gerais

1. **Matemática (GLM)**:
   - O GLM pode ser usado livremente (`glm::translate`, `glm::rotate`, `glm::lookAt`, `glm::quat`, ...); prefira-o em código novo.
   - `include/matrices.h` virou uma camada de compatibilidade sobre o GLM com os mesmos resultados de antes. Ao trocar uma chamada antiga por GLM puro, atenção: `Matrix_Translate/Scale/Rotate_*` criam a matriz do zero (`glm::translate(M, v)` multiplica sobre `M`), e `Matrix_Perspective`/`Matrix_Orthographic` recebem `near`/`far` **negativos**, enquanto o GLM espera distâncias positivas.
   - As projeções usam profundidade NDC em `[-1, 1]` (convenção do OpenGL); o Vulkan mantém essa faixa com `VK_EXT_depth_clip_control`. Não troque para as variantes `_ZO` do GLM sem mudar também o pipeline.
2. **Atualização Baseada em Tempo ($\Delta t$)**:
   - Toda cinemática, atualização de estado, animação e câmera devem usar $\Delta t = t_{atual} - t_{anterior}$ computado via `platform::Now()` (relógio de alta resolução da SDL, `include/platform/platform.h`).
   - Nenhuma velocidade ou deslocamento pode ser fixado por frame.
3. **Colisões**:
   - Os algoritmos de intersecção existentes ficam em `collisions.cpp` / `collisions.h`; não é mais obrigatório que todo teste de colisão more ali.
4. **Convenções de Commit e IA**:
   - Commits automáticos/gerados por IA devem iniciar com `IA: <descrição>`.
   - Os prompts utilizados devem ser registrados em `PROMPTS.md`.
5. **Versão do Vulkan (1.3)**:
   - O backend Vulkan mira especificamente o **Vulkan 1.3**, para rodar no maior número possível de GPUs e drivers. Não exija Vulkan 1.4 (`VK_API_VERSION_1_4`) nem recursos que só existem a partir dele.
   - Extensões fora do núcleo 1.3 só podem ser usadas como opcionais: verifique o suporte em tempo de execução e mantenha um caminho alternativo quando a extensão não estiver disponível (como já ocorre com `VK_EXT_depth_clip_control`).

---

## 2. Mapa do Projeto e Arquivos Críticos

- **Layout**: o projeto fica na raiz do repositório (`src/`, `include/`, `data/`, `tools/`); guias, notas e imagens avulsas ficam em `docs/`; `images/spec/` guarda as imagens da `SPEC.md` (local exigido pelo template da disciplina, não mover). A base Vulkan não desenvolvida está arquivada na branch `archive/vulkan-base`. O `.gitignore` é uma whitelist da raiz: arquivos `.md` na raiz são sempre versionados, mas qualquer outro arquivo ou pasta novo na raiz é ignorado até ganhar uma linha `!/<nome>` lá; dentro das pastas liberadas tudo é versionado, exceto `*.exe`, `*.o`, `__pycache__/`, `*.pyc`, `*.blend1` e o PSD editável do terreno.
- `CMakeLists.txt` / `CMakePresets.json`: Build em C++20, com Vulkan 1.3 como única API gráfica (o backend OpenGL 3.3 foi removido).
  - Presets `mingw` / `mingw-debug` no Windows e `linux` / `linux-debug` no Linux; os de build são `build`, `build-debug`, `build-linux` e `build-linux-debug`. A saída fica em `bin/<Config>/` (`bin/Linux` no Linux) e os diretórios de build em `build/vulkan*`.
  - SDL 3.4.22 (estática: janela, teclado, mouse, controles e áudio; render/GPU/câmera/diálogos/bandeja desligados), GLM 1.0.1, glslang 16.7.0, Vulkan-Headers, volk, vk-bootstrap, VMA e Jolt 5.7.0 são baixados pelo CMake (`FetchContent`, hashes fixos, em `build/<preset>/_deps`); `-DBRANQUINHO_USE_SYSTEM_DEPS=ON` usa os pacotes do sistema. O Vulkan SDK só é necessário para as validation layers.
  Não há binários em `lib/` nem cópias de bibliotecas em `include/` (só headers single-file como `stb_image.h` e `tiny_obj_loader.h`). O executável é gerado em `bin/<Config>/main.exe`, que ajusta o diretório de trabalho para a própria pasta e carrega shaders de `../../src/shaders/` e recursos de `../../data/`. **Todo caminho novo de recurso deve seguir esse padrão** (`"../../data/..."`; caminhos de catálogos como `props_catalog.txt` são relativos à raiz e prefixados com `../../` em `ResolveRepoPath`).
- `data/textures/`: texturas herdadas do template (`red_brick_diff_1k.jpg` na unidade 0 e `rocky_terrain_02_diff_1k.jpg` na unidade 1, detalhe do modo satélite). A ordem de carregamento define as unidades seguintes; não remover.
- `src/main.cpp`: Ponto de entrada, loop de renderização, despacho da entrada (`HandleSystemActions`, `HandleGameplayInput`, `HandleMouseEvents`) e gerenciamento de cena virtual.
- `include/platform/platform.h` / `src/platform/platform.cpp`: Camada de plataforma sobre a SDL3 e único lugar que inicializa a SDL e cria/destrói a janela.
  - `Init` (SDL de vídeo e controles), `CreateMainWindow` (Vulkan, redimensionável, HiDPI; tamanho e posição vindos do `settings.cfg`), `Shutdown` (depois de `gfx::ShutdownDevice`) e `SetWorkingDirectoryToExecutable` (`SDL_GetBasePath`).
  - A cada quadro, `PumpEvents()` inicia o quadro de entrada, entrega teclado, mouse e controles a `input::HandleEvent` e trata a janela: fechar (`QuitRequested`), minimizar (`IsMinimized`), mudança de tamanho (`SetPixelSizeChangedHandler` → `OnPixelSizeChanged` em `main.cpp`).
  - Modos de tela (`SetWindowMode`/`GetWindowMode`: `Windowed`, `Borderless` na resolução do monitor sem trocar o modo de vídeo, `Exclusive` com troca de modo de vídeo pela SDL na resolução de `SetExclusiveResolution`, escolhida no menu entre `GetExclusiveResolutions`: mesma proporção do desktop, de 800×600 até a do desktop; Alt+Tab minimiza e restaura o modo do desktop). No `settings.cfg`: `fullscreen`, `fullscreen_exclusive`, `exclusive_width`/`exclusive_height` (0 = nativa). O `VK_EXT_full_screen_exclusive` continua `DISALLOWED` nos dois modos: quem troca o modo de vídeo é a SDL, não o driver. Mouse relativo (`SetRelativeMouseMode`, câmeras Orbit/Bumper/Driver), `GetDisplayScale` (HUD automática) e `Now()`.
  - Coordenadas sempre em pixels do framebuffer (`GetWindowPixelSize`; o mouse já chega convertido). Funções de HUD consultam esse tamanho em vez de receber a janela.
- `include/input/input.h` / `src/input/input.cpp`: Entrada por ações. Teclado, mouse e controles (gamepad da SDL3) alimentam `input::Action` (ônibus, câmera, sistema, menus `Ui*` e câmera livre `Free*`), numa tabela única de ligações (`kBindings`) com os nomes de um futuro manifesto do Steam Input.
  - O jogo consulta `Value`, `Held`, `Pressed`, `Released` e `Triggered` (este com repetição ao segurar: menus, J/K), além de `LookDelta`/`ZoomDelta` (analógico direito e D-pad).
  - Teclado: ações por posição física (`input::Key`, scancode); teclas de símbolo pelo caractere do layout (`KeyEvent::sym`, keycode; ex.: `/` da seta de navegação). Ligações sem modificador ficam inativas com Ctrl ou Alt.
  - Editores F4/F5 e teclas F de debug usam as teclas cruas (`KeyEvents`, `KeyDown`, `KeyPressed`, `Mods`); o mouse chega por `MouseEvents` (em pixels), roteado em `HandleMouseEvents`.
  - Ao abrir/fechar o menu e ao entrar na câmera livre, `SuppressHeldUntilRelease` impede que um botão segurado passe para o novo contexto.
  - Controles: layout Xbox pela posição dos botões (`SDL_GAMEPAD_BUTTON_SOUTH` = A); joysticks sem mapeamento caem num layout genérico; mapeamentos extras opcionais em `data/input/gamecontrollerdb.txt`; `Rumble` / `RumbleTriggers` (ainda sem uso no jogo). Ao criar uma ação ou mudar um comando, atualize `kBindings`, o README e a tabela de comandos no topo de `input.h`.
- `src/shaders/shader_vertex.glsl`: Vertex shader principal (GLSL 450).
- `include/gfx/uniform_blocks.h` + `src/shaders/include/*.glsl` + `include/gfx/uniform_buffer.h` / `src/gfx/uniform_buffer.cpp`: Blocos de uniforms (UBOs, `std140`) compartilhados entre shaders (Fase 1 do `ROADMAP_VULKAN.md`); `gfx::UniformBuffer` encapsula o envio de cada bloco. `LightingBlock` (binding 0: Sol, ambiente, névoa e as 24 `point_lights`) é preenchido por `Lighting::UploadUniformBlock()`; `CameraBlock` (binding 1: `view`, `projection`, `camera_position` e `clip_plane` do reflexo da água) por `gfx::UploadCameraBlock()`, chamado no início do `renderOpaqueScene` de cada passada (e também por `Water::Draw` / `SmokeSystem::Draw`). Ambos são lidos pela cena, água, fumaça e impostores de árvores. O skybox tem câmera própria (view sem translação) e usa o `SkyBlock` (binding 4), montado a cada `Skybox::Draw`; a fumaça usa ainda o `SmokeBlock` (binding 5: `bus_inv_model` e a AABB da carroceria). `SceneBlock` (binding 2: flags `has_satellite_texture`, `has_terrain_splatmaps`, `has_terrain_pbr_maps`, `has_water_system`, `sidewalk_style` e o fade das árvores `tree_*`) é alterado pelos setters `gfx::SetWaterSystemActive`, `gfx::SetTreeFade` etc., que guardam uma cópia na CPU e só reenviam o bloco quando algo muda. Shaders que usam esses dados não devem declarar uniforms avulsos com os mesmos nomes (`view`, `projection`, `camera_position`, `clip_plane`, `has_water_system`, ...), pois o link falha. `WaterBlock` (binding 3: tempo, `WaterConfig`, ondas, `u_Ripples[32]` e `u_WakePoints[64]`, com os mesmos nomes `u_*` dos antigos uniforms) é montado e enviado a cada `Water::Draw` e lido pelos dois shaders da água.
- `include/gfx/render_state.h` / `src/gfx/render_state.cpp`: Estado de rasterização usado por todo o jogo: `gfx::SetBlendMode(Opaque | Alpha | AlphaKeepDstAlpha | Additive | AlphaAdditive | Premultiplied)`, `SetDepthTest`, `SetDepthWrite`, `SetDepthCompare(Less | LessEqual | Always)`, `SetCullMode(None | Back)`, `SetColorWrite` e `InitRenderState` (frente CCW, descarte da face traseira), `SetDepthBias`, `SetClipPlaneEnabled` e `SetLineWidth`. No Vulkan esse estado entra na chave do pipeline de cada draw (`src/gfx/vulkan/pipeline.cpp`).
- `include/gfx/mesh.h` / `src/gfx/mesh.cpp`: Buffers de GPU, malhas e draws com handles opacos (`gfx::BufferHandle`, `gfx::MeshHandle`). `CreateBuffer` / `UpdateBuffer` / `ResizeBuffer` (Static, Dynamic ou Stream), `CreateMesh(MeshDesc)` com bindings (por vértice ou por instância), atributos e index buffer `uint32` opcional, `AttachVertexBuffer` (matrizes por instância de árvores e props, `Mat4Attributes(4, 3)`), `Draw` / `DrawIndexed` / `MultiDrawIndexed` e o utilitário `DynamicQuad` (quad x, y, u, v de UI e efeitos). `SceneObject::mesh` é a malha compartilhada pelos objetos do mesmo `.obj`. Não chame a API Vulkan fora de `src/gfx/`. A topologia pertence à malha (uma malha por topologia, mesmo sobre o mesmo buffer); `gfx::SetLineWidth` fica em `render_state`.
- `include/gfx/texture.h` / `src/gfx/texture.cpp`: Texturas e samplers com handles (`gfx::TextureHandle`, `gfx::SamplerHandle`). `CreateTexture(TextureDesc, PixelData, dados)` (2D ou array; formatos `R8`, `RGB8`, `RGBA8`, `SRGB8`, `SRGB8_Alpha8`, `RGB16F`; mipmaps; amostragem própria com filtro, wrap e anisotropia), `UpdateTexture` (retângulo de uma camada, ex.: pincel do editor nos splatmaps), `GenerateMipmaps`, `CreateSampler` / `SetSamplerAnisotropy` e `BindTexture(unidade, textura, sampler)`. As texturas do terreno continuam ligadas permanentemente às unidades 0..8 e 16..18. Cada unidade é o binding de mesmo número do set 1 dos shaders; unidades a partir de 47 (`kScratchTextureUnit`) são reservadas.
- `include/gfx/render_target.h` / `src/gfx/render_target.cpp`: Alvos de renderização com `gfx::RenderTargetHandle` (o handle nulo é a janela). `CreateRenderTarget(RenderTargetDesc)` com cor (textura amostrável com mipmaps opcionais, renderbuffer multisample com `samples > 1`, ou `external` para camadas via `SetColorLayer`) e profundidade (`Depth24` / `Depth24Stencil8`, amostrável ou não); `BindRenderTarget` (liga o multisample só em alvos MSAA; não mexe no viewport), `SetViewport`, `Clear`, `BlitColor` (resolve MSAA) e `BlitDepth`, `GetColorTexture` / `GetDepthTexture`. `AntiAliasing::GetActiveSceneTarget()` é a origem das cópias de refração da água e de profundidade do Sol. A cena é sempre desenhada num alvo próprio na resolução interna (janela × escala de renderização do menu, `g_Config.render_scale`), e `AntiAliasing::EndScenePass` a entrega à janela (FXAA/resolução do MSAA e ampliação bilinear); água e Sol usam a resolução interna, e HUD/menu a da janela. `render_state` também tem `SetDepthBias` (polygon offset) e `SetClipPlaneEnabled` (recorte do reflexo da água).
- `include/gfx/program.h` / `src/gfx/program.cpp`: Programas de shader com `gfx::ProgramHandle`. `CreateProgramFromFiles(vs, fs)` expande `#include` e liga os blocos compartilhados de `uniform_blocks.h`. Arquivo ausente encerra o jogo; se a compilação ou a ligação falhar, retorna o handle nulo e imprime o log. Não há mais shaders embutidos no código: todo shader fica em `src/shaders/` (ex.: `shader_ui_quad_vertex.glsl`, comum aos quads de UI) e entra na validação SPIR-V. `UseProgram`, `GetUniformLocation` (`gfx::UniformLocation`, nula se o uniform não existir) e `SetUniform` (int, float, vec2/3/4, mat3, mat4) para o programa em uso. `g_GpuProgramID` é o `gfx::ProgramHandle` do programa principal.
- `include/gfx/shader_source.h` / `src/gfx/shader_source.cpp` + `src/gfx/spirv_compiler.cpp` + `tools/shader_compiler.cpp`: Shaders de arquivo em GLSL 450 (`#version 450`), compilados para SPIR-V pelo glslang ao carregar o jogo e no recarregamento (tecla **R**).
  - **Carregamento:** `gfx::LoadShaderSource(caminho, saida)` expande os `#include` (relativos ao arquivo, com `#line`); `#version` só no arquivo principal.
  - **Regras ao escrever ou alterar um shader:**
    - variáveis entre estágios levam `layout(location = n)`, igual nos dois estágios;
    - saídas do fragment shader usam `layout(location = 0) out`;
    - blocos compartilhados usam `layout(std140, set = 0, binding = b) uniform Nome { ... };`, com `b` igual ao binding point de `gfx/uniform_blocks.h`;
    - samplers usam `layout(set = 1, binding = u) uniform sampler2D Nome;`, com `u` igual à unidade passada a `gfx::BindTexture` no C++. Unidades 47 ou acima são reservadas;
    - use `gl_VertexIndex` / `gl_InstanceIndex`;
    - uniforms avulsos ficam em um bloco `layout(push_constant)` (máximo 256 bytes). Exemplos: `include/object_constants.glsl` (estado por objeto, espelhado por `gfx::ObjectConstants` em `object_uniforms.h`; mude os dois juntos) e os blocos `WaterConstants`/`FxaaConstants`.
  - **Validação no build:** o alvo CMake `shaders` (parte do build padrão; glslang 16.7.0 via `FetchContent`; `-DBRANQUINHO_BUILD_SPIRV=OFF` desliga) roda `shader_compiler`. Ele compila e liga cada par listado em `SHADER_PROGRAMS` (`CMakeLists.txt`) para SPIR-V em `build/<preset>/shaders/` e confere, contra os headers C++:
    - locations entre estágios;
    - set/binding/tamanho dos blocos;
    - unidades dos samplers;
    - push constants de no máximo 256 bytes e os offsets de `ObjectConstants`.

    **Todo par vertex/fragment novo deve entrar em `SHADER_PROGRAMS`.** Quando os dois estágios usam push constants, declare o mesmo bloco nos dois arquivos; a ligação do glslang confere que são iguais.
- **Camada `gfx::`:** os headers de `include/gfx/` são a API usada pelo jogo; `src/gfx/vulkan/` a implementa sobre o Vulkan 1.3 (`src/gfx/vulkan/context.h` é interno).
  - Partes independentes da API em `src/gfx/`: `shader_source.cpp`, `spirv_compiler.cpp`, `scene_uniforms.cpp` (CameraBlock/SceneBlock montados na CPU) e `mesh_common.cpp` (`Mat4Attributes`, `DynamicQuad`).
  - A organização interna está no cabeçalho de `src/gfx/vulkan/context.h`. A API ainda segue o modelo do OpenGL (estado global, "atualiza e desenha", origem embaixo nos alvos offscreen); as convenções que o reproduzem estão no `ROADMAP_VULKAN.md`, Fase 3, passo 2.
    - O binding de cada sampler é fixo no shader. Se o C++ passar outra unidade em `SetUniform`, o backend avisa no terminal.
    - Use `gfx::SaveScreenshotOnNextPresent(caminho)` (PPM) para capturar quadros e comparar mudanças visuais.
    - **Cache em disco:** os programas compilados ficam em `shader_cache/` (`<hash do fonte>.prog`). Ao mudar o formato de `SpirvReflection`, aumente `kSerialVersion` em `src/gfx/spirv_compiler.cpp`; ao trocar a versão do glslang, mude a etiqueta em `CacheName` (`src/gfx/vulkan/program.cpp`).
  - Estado do Vulkan e próximos passos: seção "Fase 3" do `ROADMAP_VULKAN.md`.
- `include/gfx/device.h` / `src/gfx/vulkan/device.cpp`: Dispositivo e quadros (a janela é da camada de plataforma).
  - Ciclo de vida: `InitializeDevice(platform::GetNativeWindow())` (superfície e extensões de instância pela SDL), `Present()` (fim do quadro), `SetVsync` e `ShutdownDevice()` (antes de `platform::Shutdown`).
  - Consultas e depuração: `GetDeviceInfo`, `WaitIdle` e `CheckErrors(onde)` (conta os erros das validation layers). Fora de `src/gfx/` nenhum arquivo inclui headers do Vulkan: use `std::uint32_t`/`std::int32_t` e a API `gfx::`.
- `include/gfx/object_uniforms.h` / `src/gfx/vulkan/object_uniforms.cpp`: Estado por objeto do programa principal (`model`, `object_id`, `use_instancing`, bbox, material PBR, modo de alfa, `prop_tint`/`prop_alpha`, UVs do retrovisor). Os módulos usam `gfx::SetModelMatrix`, `gfx::SetObjectId`, `gfx::SetMaterialKd`, `gfx::SetTint` etc.; cada valor vale para os draws seguintes e o conjunto forma o bloco de push constants `ObjectConstants`, enviado a cada draw do programa principal. A struct C++ e o bloco GLSL devem mudar juntos (os `static_assert` e o `shader_compiler` conferem o layout).
- `src/shaders/shader_fragment.glsl`: Fragment shader com modelo de iluminação e mapeamento UV.
- `include/matrices.h`: Transformações afins, câmera e projeções (camada de compatibilidade sobre o GLM; ver seção 1).
- `data/branquinho/branquinho.obj` / `.mtl` + `data/branquinho/textures/` (nomes de arquivo em minúsculas e sem espaços, pois o Linux diferencia maiúsculas; ao reexportar do Blender, confira se o `.mtl` segue igual): Modelo do ônibus Mascarello Gran Midi (v2, com interior). Texturas vêm do `map_Kd` do `.mtl` (cada arquivo carregado uma vez); cor, brilho, verniz e modo de alfa (recorte / vidro translúcido / oculto) ficam na tabela de `src/bus_materials.cpp`, indexada pelo nome do material sem o sufixo `-NN` do Blender. Ao carregar, `MoveBusOriginToRearAxle` (scene.cpp) translada a origem para o eixo traseiro ao nível do chão (Y up, frente em -Z). Vidros são desenhados por último (`Bus::DrawGlass`). Os objetos `CH_X_*` (gotas de chuva, `regen.tga`) ficam ocultos. A pasta `data/branquinho/Model/` (arquivos `.o3d`/`.cfg` do OMSI) não é usada pelo jogo.
- `SPEC.md`: Especificação aprovada pela disciplina.
- `docs/TERRAIN_TECHNICAL_REFERENCE.md`: Documentação técnica completa do pipeline de terreno 16-bit (`vale.png`/`vale_processed.png`), splatmaps de 8 materiais, edição visual de máscaras no Affinity Photo (`data/terrain/terreno_editavel.psd` + `tools/terrain_psd_tool.cpp`), controles atuais de câmera/iluminação e arquitetura planejada de colisões na borda do asfalto. **Agentes trabalhando em terreno, texturas/PSD ou colisões devem ler este arquivo primeiro.**
- `tools/normalize_asphalt.py`: Script offline de retificação geométrica do asfalto principal (`splatmap_0.r`), normalização de largura e filtragem de árvores sobre a pista.
- `src/bus_physics.cpp` / `include/bus_physics.h`: Física do ônibus com o Jolt Physics 5.7.0 (`BusPhysics`, criado por `Bus::EnsurePhysics` na primeira `UpdatePos`).
  - O Jolt simula corpo rígido, suspensão e pneus. Os comandos continuam em `Bus::UpdatePos` (pedais, seletor D/R, freio de mão), e `Bus::ApplyPhysicsState` copia a pose interpolada para `position`/`yaw`/`pitch`/`roll`, `speed`, `wheel_offset_*`, as acelerações e o estado do motor (`engine_rpm`, `engine_load`, `transmission_gear`, `transmission_neutral`, `converter_lockup`).
  - Tração: `src/bus_drivetrain.cpp` / `include/bus_drivetrain.h` (`BusDrivetrain`, sem Jolt), integrado em cada passo da física com 4 subpassos, com os dados reais do Volksbus 17.230 EOD no topo do `.cpp` (motor MWM 6.12 TCE, câmbio manual Eaton FSB-6406 A, redução 4,56:1; valores sem fonte marcados "estimado"). Motor com curva de torque, atrito/freio-motor, governadores e inércia (a rotação é um estado); embreagem a seco com controle automático (abre parada e abaixo de 850 rpm sem acelerar: o ônibus não anda sozinho; morde pelo giro do motor na arrancada); trocas automáticas em fases (abre a embreagem e corta o acelerador, neutro casando o giro, fecha a embreagem), saída em 2ª no plano e em 1ª em aclive. A força sai no eixo traseiro, limitada pela aderência (`kMaxTractionAccel`). Ao mudar relações ou pontos de troca, mantenha a regra de histerese do comentário em `UpdateControl`.
  - Passo fixo de 60 Hz (acumulador do Δt real), job system de uma thread.
  - As rodas tocam o chão por `Collisions::GetDriveableSurfaceHeight` (testador próprio, sem heightfield no Jolt); meio-fio e guarda-corpos continuam em `collisions.cpp`, aplicados a cada passo.
  - Espaço do corpo = espaço do modelo em metros (origem no eixo traseiro ao nível do chão, frente em -Z). Por isso as molas usam rigidez explícita (não o modo "frequência") e não há barras estabilizadoras; ver os comentários no arquivo antes de mexer nesses parâmetros.
  - O destrutor imprime o tempo médio e máximo do passo.
- `src/audio.cpp` / `include/audio.h`: Som do motor (amostras `data/branquinho/sound/engine_rpm_N_{loaded,unloaded}.wav`, `engine_start`/`engine_stop`), com RPM e carga lidos do motor simulado (`Bus::engine_rpm` / `engine_load`, ver `bus_drivetrain.cpp`; o áudio só suaviza); a rotação de cada amostra (`kSampleRpm`) vem do `.cfg` de som original do ônibus no OMSI (`17.210OD.cfg`: amostras 1–9, 12 e 14, de 575 a 2300 `engine_n`), esticada para a lenta do MWM (750 rpm); as amostras 10, 11 e 13 não são usadas. `*_loaded.wav` toca com carga e `*_unloaded.wav` aliviado (o som interno do OMSI usa o contrário, mas o usuário preferiu assim); as `loaded` 6 e 7 soam sem carga e ficam de fora (`kSampleUsed`): nessa faixa o som com carga estica as amostras 5 e 8, e o aliviado usa as `unloaded` 6 e 7. Mixagem própria sobre o áudio da SDL3: os `.wav` são lidos com `SDL_LoadWAV` (convertidos para float mono na taxa original) e o mixer alimenta um `SDL_AudioStream` no dispositivo padrão; o subsistema de áudio é iniciado pelo próprio `BusAudio` (sem som, o jogo segue). Teclas **E** (liga/desliga motor) e **M** (mudo). Efeitos sonoros (canais `BusAudioSfxChannel`, tabela `kSfxInfo`, disparados em `BusAudio::Impl::UpdateEffects` a partir do estado do `Bus`): portas `pt1_*` (dianteira) / `pt2_*` (traseira) ao mudar o alvo da porta; `freando.wav` em loop com o pedal de freio (`Bus::brake_pedal_active`) pressionado em movimento; `freiosolta.wav` ao soltar o freio (mais curto e mais baixo se o freio foi segurado por menos de 2 s); `reverse.wav` em loop com a ré engatada e o sistema elétrico ligado; `freiodemao_on/off.wav` ao puxar/soltar o freio de mão; `balao.wav` a cada 1–4 min com o motor ligado, quando o ônibus estiver parado.
- `tools/generate_lightpoles.py` e `data/terrain/lightpoles.txt`: Gerador offline e arquivo editável de postes com IDs estáveis ao longo do asfalto principal.
- `src/particles.cpp` / `include/particles.h` + `src/shaders/shader_smoke_{vertex,fragment}.glsl`: Sistema de partículas de fumaça dos pneus e escapamento (`SmokeSystem` / `g_Smoke`).
- `src/mirrors.cpp` / `include/mirrors.h`: Retrovisores externos com câmera traseira fixa renderizada em FBO (`RearViewMirrors` / `g_Mirrors`).
- `src/ducks.cpp` / `include/ducks.h` + `data/duck/` + `tools/generate_duck_routes.py`: Patos (`DuckSystem` / `g_Ducks`) nadando na represa em rotas de Bézier cúbica lidas de `data/duck/duck_routes.txt` (ver seção 8).

---

## 3. Especificação Técnica da Etapa 1: Cinemática do Ônibus e Câmera

### 3.1 Limpeza de `main.cpp`
- Remover carregamento de malhas de teste não utilizadas (`sphere.obj`, `bunny.obj`).
- Remover variáveis globais legadas de exercícios anteriores:
  - Euler angles (`g_AngleX`, `g_AngleY`, `g_AngleZ`).
  - Hierarquia de braço/torso (`g_ForearmAngleX/Z`, `g_TorsoPositionX/Y`).
- Limpar callbacks:
  - Em `MouseButtonCallback` e `CursorPosCallback`, remover controles do botão direito e botão do meio.
  - Em `KeyCallback`, remover manipulação das teclas X, Y, Z e Espaço.
  - Remover funções de debug de matrizes de texto da tela (`TextRendering_ShowModelViewProjection`, `TextRendering_ShowEulerAngles`).
- Eliminar renderização redundante do ônibus (remover chamadas duplicadas com `glDisable(GL_CULL_FACE)` consecutivas).

### 3.2 Ajustes de Parâmetros de Cena
- Escalar o plano do chão (`the_plane`) para um valor amplo (sugestão: $50 \times 1 \times 50$ ou superior).
- Expandir o plano de corte traseiro (`farplane`) para evitar culling de profundidade a distâncias curtas (mínimo de $-150.0f$).

### 3.3 Tratamento de Input do Teclado

> **Histórico:** era a entrada da entrega da disciplina (GLFW). Hoje teclado, mouse e controles passam pela camada de ações (`include/input/input.h`, ver seção 2).
- Implementar flags de estado:
  ```cpp
  bool g_KeyW = false;
  bool g_KeyA = false;
  bool g_KeyS = false;
  bool g_KeyD = false;
  ```
- Atualizar flags no `KeyCallback` com `GLFW_PRESS` / `GLFW_RELEASE`.

### 3.4 Cinemática e Orientação do Veículo

> **Histórico:** a cinemática abaixo era a da entrega da disciplina. Hoje a dinâmica vem do Jolt (`src/bus_physics.cpp`, ver seção 2); continuam valendo a convenção de orientação (frente em -Z, `yaw` em `Matrix_Rotate_Y`) e a matriz Model.
- **Orientação original do modelo**: O modelo `.obj` exportado do Blender possui convenção $Z$-up. A conversão padrão usa rotação de $-\pi/2$ em $X$.
- **Variáveis de estado**:
  ```cpp
  glm::vec4 g_BusPos = glm::vec4(0.0f, -0.4f, 0.0f, 1.0f);
  float g_BusYaw = 0.0f;       // Orientação em radianos no plano horizontal
  float g_BusSpeed = 0.0f;     // Velocidade escalar (m/s)
  ```
- **Cinemática**:
  - Aceleração: ao pressionar `W`, incrementar velocidade considerando taxa de aceleração e $\Delta t$.
  - Frenagem / Marcha ré: tecla `S` desacelera / inverte velocidade.
  - Atrito: quando nem `W` nem `S` estiverem ativas, aplicar desaceleração por amortecimento proporcional a $\Delta t$.
  - Esterçamento: teclas `A` / `D` alteram `g_BusYaw` proporcionalmente à velocidade e direção (impedir rotação pura em repouso estático).
  - Vetor diretor frontal: derivado da orientação $\theta = \text{yaw}$.
    $$\vec{f} = \begin{pmatrix} \sin(\text{yaw}) \\ 0 \\ \cos(\text{yaw}) \\ 0 \end{pmatrix}$$
  - Atualização de posição: $\vec{p}_{novo} = \vec{p} + \vec{f} \cdot (\text{speed} \cdot \Delta t)$.
- **Composição da Matriz Model do Ônibus**:
  $$M_{bus} = \text{Translate}(g\_BusPos) \times \text{Rotate}_Y(g\_BusYaw) \times \text{Rotate}_X(-\pi/2) \times \text{Scale}(s_x, s_y, s_z)$$

### 3.5 Câmera Orbital (Look-At) Acompanhando o Ônibus
- Coordenadas esféricas mantidas por `g_CameraTheta`, `g_CameraPhi` e `g_CameraDistance`.
- Look-at point:
  $$\vec{l} = g\_BusPos + \begin{pmatrix} 0 & h_{offset} & 0 & 0 \end{pmatrix}^T$$
- Posição da câmera:
  $$\vec{c} = \vec{l} + \begin{pmatrix} r \cos(\phi) \sin(\theta) \\ r \sin(\phi) \\ r \cos(\phi) \cos(\theta) \\ 0 \end{pmatrix}$$
- View matrix gerada via `Matrix_Camera_View(\vec{c}, \vec{l} - \vec{c}, \vec{up})`.

---

## 4. Próximos Marcos Arquiteturais (Backlog Técnico)

1. **Câmera em Primeira Pessoa / Cockpit**:
   - Extrair matriz de transformação vinculada ao referencial local do veículo para simular a câmera no banco do motorista.
2. **Sub-hierarquia de Malhas do OBJ**:
   - Particionar a chamada de desenho de `shapes` para manipular separadamente nós de rodas (`_wheel_rr_...`) e portas (`_rdoor_...`) aplicando transformações locais compostas no pipeline.
3. **Shader de Iluminação e Mapeamento de Materiais**:
   - Passar atributos dos materiais de `branquinho.mtl` para uniforms e implementar modelo de iluminação fotométrica compatível com a especificação (BRDF / Blinn-Phong com atenuação).
4. **Colisões**:
   - Implementar em `collisions.cpp` funções de intersecção Ray-AABB, OBB-OBB e Sphere-AABB com resposta de impulso ou resolução de penetração.
5. **Sistema de Partículas**:
   - Buffer de instâncias ou billboard de partículas com vida útil, velocidade e escala para emissores localizados nas coordenadas das rodas.

---

## 5. Pipeline de Normalização do Asfalto e Iluminação Pública (Postes)

### 5.1 Normalização Geométrica do Asfalto (`tools/normalize_asphalt.py`)
- **Segurança por Backups**: Na primeira execução, preserva `data/terrain/splatmap_0.backup.png`, `data/terrain/splatmap_1.backup.png` e `data/terrain/trees.backup.txt`. Novas execuções sempre leem desses backups (evitando erosão cumulativa) e `--restore` reverte tudo ao estado original. `data/terrain/terreno_editavel.psd` **não** é sobrescrito automaticamente.
- **Escala Métrica Anisotrópica**: Os splatmaps (`2048 × 2048`) cobrem `1930.0 m × 1703.0 m` (`SX ≈ 0.9424 m/px`, `SY ≈ 0.8315 m/px`). Toda EDT métrica, simplificação, suavização e rasterização SDF opera em **metros**.
- **Limpeza e Esqueletização**: Preenche apenas micro-buracos `< 25 px` (preservando canteiros centrais estreitos como o da Av. Bento Gonçalves), remove ilhas espúrias `< 50 px` e extrai o esqueleto 1-px via afinamento Zhang-Suen.
- **Grafo Viário e Cruzamentos**: Colapsa micro-arestas entre junções, poda galhos espúrios e pareia trechos colineares em cruzamentos `T`/`X` (`dot < -0.72` e diferença de largura `<= 18%`), recortando `1.5 * r_junc` de esqueleto em ambos os lados da junção para eliminar entalhes em "V" na borda oposta. Junções não pareadas são recentralizadas sobre o eixo das vias opostas e ramais laterais são encaixados na via principal já suavizada.
- **Retas, Concordâncias e Largura Constante**: Aplica Ramer-Douglas-Peucker (`--rdp-epsilon 2.6`) com fusão colinear (`< 6°`) para gerar trechos retos exatos e insere concordâncias Bézier quadráticas G¹ nas curvas. Cada via recebe uma única largura constante (`--width-scale 0.86`, `--width-trim 0.15`, faixa `7.6 m – 26.0 m`), com transição suave de `18 m` apenas quando uma via encontra outra mais larga.
- **Smooth-Min Local e Rampa SDF Linear**: Combina os SDFs individuais com *smooth-min* polinomial restrito às interseções (`--junction-smooth-k 5.5`, decaindo de `16 m` a `28 m`, `0` fora de cruzamentos para manter canteiros abertos). Codifica `splatmap_0.r` com rampa linear não-clipada de `3.4 m` centrada em `kAsphaltIso = 0.45`, garantindo bordas de meio-fio com erro `< 2 cm` no Marching Squares de `scene.cpp` enquanto `v_terrain_zone` mantém corte visual nítido no fragment shader.
- **Filtragem de Árvores e Preview**: Remove de `data/terrain/trees.txt` troncos com `global_sdf < max(0.85, 0.45 * scale + 0.40)` ou sobre asfalto secundário (`splatmap_0.g`). Salva o comparativo em `data/terrain/asphalt_normalize_preview.png`.

### 5.2 Posicionamento e Renderização de Postes (`tools/generate_lightpoles.py` e `lighting.cpp`)
- **Geração sobre Asfalto Principal**: `tools/generate_lightpoles.py` lê `splatmap_0.r >= 115` (asfalto principal), calcula o SDF métrico (`edt_out - edt_in`) e seu gradiente suavizado 3×3, amostrando as vias a cada `--spacing 42.0 m` com base a `--curb-offset 0.65 m` fora do meio-fio, `--junction-clearance 14.0 m` e distância mínima `--min-pole-dist 24.0 m` (`16.0 m` entre lados opostos).
- **Seleção Automática de Lado**: Pistas duplas com canteiro central (sondado até `28 m`) recebem postes nas bordas externas de ambos os sentidos; pistas simples recebem em um lado consistente; pistas largas sem canteiro (`>= 15 m`) recebem em ambos os lados intercalados (`spacing / 2`).
- **Orientação e Validação**: O braço de `lightpole.obj` estende-se em `+Z` (`3.71 * scale ≈ 1.855 m` para `scale = 0.5`). A rotação usa `atan2(in_x, in_z)` com `(-grad(sdf))` compatível com `Matrix_Rotate_Y` de `matrices.h`, validando *overhang* sobre o asfalto (`sdf(cabeça) < -0.15 m`), evitando concreto secundário (`splatmap_0.g`), água, prédios, borda do mapa e colisões com troncos de `trees.txt`.
- **Arquivo Editável e Preview**: Salva em `data/terrain/lightpoles.txt` no formato `id world_x world_z rotation_y_deg scale` (IDs estáveis: apagar uma linha não renumera os demais postes) e gera `data/terrain/lightpoles_preview.png`.
- **Integração no jogo (`lighting.h`, `lighting.cpp`, `shader_fragment.glsl`, `main.cpp`)**:
  - `LoadStreetLampsFromFile` carrega os postes mantendo cada `id`.
  - `UploadUniformBlock` (bloco `LightingBlock`) envia primeiro os faróis ativos do ônibus (`L`/`P`) e preenche os demais slots até `MAX_POINT_LIGHTS = 24` com os postes mais próximos de `focus_pos` dentro de `200 m` XZ (com *fade* suave entre `150 m` e `200 m`).
  - `DrawLightPoles` aplica *culling* de geometria (`450 m` no modo normal; sem limite no modo câmera livre `F11`).
  - `DrawLightPoleIDs` projeta rótulos `#ID` acima dos postes próximos (`130 m` normal / `220 m` câmera livre), alternáveis em tempo real pela tecla **`F9`**.

---

## 6. Sistema de Partículas de Fumaça (`particles.cpp` e `shader_smoke_*.glsl`)

- **Renderização Instanciada (Option A + C)**: `SmokeSystem` (`g_Smoke`) mantém um *pool* fixo de `512` partículas sem alocações por frame, ordenadas *back-to-front* e desenhadas em 1 draw instanciado (`gfx::Draw`) após `Bus::DrawGlass` (blend `AlphaKeepDstAlpha`, sem escrita de profundidade e sem culling).
- **Textura Procedural (`256×256` RGBA)**: Gerada em `SmokeSystem::Init()` com fBm *domain-warped* (`R` = densidade em fiapos, `G/B` = gradiente 2D empacotado para relevo volumétrico, `A` = detalhe fino).
- **Shaders (`shader_smoke_vertex.glsl` / `shader_smoke_fragment.glsl`)**:
  - Extraem `cam_right`, `cam_up` e `cam_forward` diretamente da matriz `view` (sem helpers do GLM) e aplicam rotação individual no *quad*.
  - Aplicam *soft-fade* de contato com o solo (`smoothstep(-0.04, 0.28, v_world_pos.y - v_ground_y)`) e *soft-fade* contra o interior da carroceria (`bus_inv_model` + AABB de `Carroceria`), descartando fragmentos com `alpha < 0.008` antes do loop de luzes.
  - Reconstroem normal esférica 3D perturbada pelo gradiente `G/B`, calculam *wrap diffuse* + *back-scattering* solar (com hook `shadow_visibility = 1.0` para futuro Shadow Mapping), somam até `24` `point_lights[]` (postes, faróis, freio, ré e piscas), e aplicam correção gamma + névoa exponencial. Recarregáveis via tecla **`R`** (`g_Smoke.ReloadShaders()`).
- **Deflexão Física e Gatilhos (`bus.h` / `bus.cpp` / `particles.cpp`)**:
  - `ComputeBusInverseModel` (via `matrices.h`) deflete partículas que invadam a AABB da `Carroceria` para fora das faces laterais/traseira.
  - `Bus` expõe `rear_wheel_angle`, `handbrake_active`, `is_burnout_active`, `longitudinal_accel` e `lateral_accel`. Segurar `Espaço` + acelerar mantém o freio de mão travado para *burnout* (rodas traseiras giram rápido); em movimento com freio de mão, as rodas traseiras travam.
  - **6 gatilhos**: (1) *burnout* nas rodas traseiras, (2) frenagem com freio de mão em movimento (`|speed| > 3.0`), (3) frenagem brusca no pedal nas 4 rodas (`brake_force > 0.72 * brake_max && |speed| > 6.5`), (4) arrancada brusca / aclive forte (`terrain_pitch > 0.07`), (5) curva em alta velocidade nas rodas externas (`|lateral_accel| > 4.2 && |speed| > 5.0`), e (6) emissão sutil de escapamento na traseira esquerda sob o para-choque (`VW 17-230 EOD`) quando `engine_on`.

---

## 7. Retrovisores Externos (`mirrors.cpp`)

- **Descoberta e Geometria (`RearViewMirrors::Init`)**: Localiza no `ObjModel` em CPU (já deslocado por `MoveBusOriginToRearAxle`) os subconjuntos de vidro dos retrovisores externos pelos nomes-base de material via `BusMaterialBaseName`: `reflexion0.bmp` (esquerdo) e `reflexion1.bmp` (direito), computando `bbox_min`/`bbox_max` individuais. Os espelhos internos `reflexion2.bmp` e `reflexion5.bmp` não são renderizados dinamicamente.
- **Câmeras Virtuais e FBOs (Opção B)**: Cada espelho usa uma câmera fixa no referencial do ônibus (`Matrix_Camera_View` e `Matrix_Perspective` com near `-0.05` e far `-400.0` via `matrices.h`), posicionada fora da carroceria (`body_min.x - 0.10` no esquerdo; `body_max.x + 0.10` no direito, `z = bbox_max.z + 0.05`) com leve guinada externa e inclinação para baixo (`(-0.10, -0.06, 1.0)` e `(0.13, -0.06, 1.0)`). O FOV vertical é `28°` no esquerdo e `38°` no direito (simulando espelho convexo). Cada espelho possui um render target `256 × round(256/aspect)` (`RGBA8` com mipmaps + profundidade `Depth24`).
- **Passadas, Culling e Prevenção de Feedback**: Antes da passada de reflexo da água e da cena principal em `main.cpp`, `ShouldRender` verifica distância `< 70 m`, orientação do vidro voltada à câmera (`dot(normal_w, camera_pos - center_w) > 0`) e alternância entre espelhos por quadro (`(frame_index + i) % 2 == 0`). A cena opaca é desenhada com `reduced_detail = true` (árvores `120 m`, postes `220 m`, props `260 m`, sem água/fumaça/HUD). Durante a passada (`IsRenderingPass()`), `BindForMaterial` retorna `false` para evitar leitura da textura do próprio FBO em escrita.
- **Shader (`MIRROR = 20`)**: Em `Bus::DrawParts`, os materiais dos retrovisores ligam a textura do FBO na unidade `kMaterialTextureUnit` (15) e enviam `mirror_uv_min`/`mirror_uv_max`. Em `shader_fragment.glsl`, o ramo `MIRROR` projeta `position_model.xy` na bbox, inverte `U` (`1.0 - uv.x`), aplica vinheta nas bordas e converte a cor do FBO de sRGB para linear (`pow(refl, 2.2) * 0.85`) via `emissive` com `Kd0 = 0`.

---

## 8. Patos na Represa (`ducks.cpp`, `data/duck/`)

- **Modelo**: `data/duck/duck.obj` (Y up, frente em `-Z`, ~1.08 m; textura `textures/mallard-hen.jpg` via `map_Kd`) carregado com `LoadPropModelToVirtualScene` (prefixo `duck_`) e desenhado com `object_id = PROP` (metálico 0, rugosidade 0.62). Adultos em escala `0.5`; filhotes em `0.22` com `prop_tint` amarelado. `duck.blend`/`source/duck.fbx` não são usados pelo jogo.
- **Rotas (obrigatoriamente Bézier)**: `data/duck/duck_routes.txt` lista, por rota, `route <id> <nome> <num_patos> <vel_m_s> <espacamento_m> <familia 0/1>` seguido de `3N` linhas `cp x z` e `end`. O segmento `k` é a Bézier cúbica `(P[3k], P[3k+1], P[3k+2], P[3k+3 mod 3N])` (laço fechado). `DuckSystem` avalia a forma de Bernstein e a derivada analítica (orientação `yaw = atan2(-t.x, -t.z)`), com tabela de comprimento de arco (32 amostras/segmento) para velocidade constante em m/s. Rotas com `familia = 1` têm a mãe à frente e filhotes atrás a `espacamento` m; `espacamento <= 0` distribui os patos pela rota. A tecla **R** também recarrega as rotas.
- **Gerador**: `tools/generate_duck_routes.py` reamostra o canal B de `splatmap_1.png` na mesma grade 1 m de `Water::BuildWaterMesh`, calcula a EDT até a margem, gera elipses perturbadas orientadas pelo eixo local do lago (PCA), converte Catmull-Rom fechada -> Bézier C1 e valida margem `>= 5 m` e separação `>= 3 m` entre rotas. Preview em `data/duck/duck_routes_preview.png`. Editar `ROUTE_SPECS` para mudar rotas.
- **Integração com a água** (`water.cpp`):
  - `Water::SampleSurfaceHeight` reproduz na CPU `shader_water_vertex.glsl` (elevação da malha + 3 ondas + ripples) nos vértices da célula e interpola pelos mesmos triângulos; os patos usam a média de 5 amostras para a altura (calado `0.13 * escala`) e as diferenças frente/trás e direita/esquerda para arfagem/rolagem. **Qualquer alteração na fórmula de ondas/ripples do vertex shader deve ser replicada em `Water::VertexSurfaceY`.**
  - `kMaxRipples = 32` (igual a `MAX_WATER_RIPPLES` em `src/shaders/include/water_block.glsl` e a `gfx::kMaxWaterRipples`; um `static_assert` em `water.cpp` confere). `AddRipple` ocupa um slot expirado ou substitui o de menor energia restante (`strength * exp(-1.15 * idade)`), então esteiras fracas dos patos não apagam ondas fortes do ônibus.
  - Patos a menos de `90 m` da câmera emitem pontos de esteira (`Water::AddWakePoint`, `kMaxWakePoints = 64` = `MAX_WATER_WAKES` = `gfx::kMaxWaterWakes`, força `0.55` adulto / `0.30` filhote) a cada ~0.22 m (0.16 m filhote) nadados, na traseira. A esteira só altera a normal no fragment shader (anéis a 0.30 m/s, mais lentos que o pato, formando um V; sem malha, sem espuma, sem réplica na CPU).
  - Os ripples do ônibus (`AddRipple`) só disparam quando `bus.position.y < superfície + 0.5 m` (não sobre a ponte).
- **Renderização**: `g_Ducks.Draw` roda dentro de `renderOpaqueScene` (cena principal, reflexo planar da água e retrovisores), apenas com a água ativa (fora do modo satélite), até `350 m` (`120 m` em `reduced_detail`).

