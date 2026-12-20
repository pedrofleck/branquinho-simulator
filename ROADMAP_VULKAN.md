# Plano de Evolução & Migração para Vulkan — *Branquinho: Rota do Vale*

Este documento organiza os próximos passos para evoluir o **Branquinho: Rota do Vale** após a conclusão da disciplina:
1. **Revisão crítica das ideias levantadas** (o que faz sentido, onde há armadilhas escondidas e pontos de atenção);
2. **Plano de Curto Prazo**: como migrar o jogo atual **1:1 para Vulkan 1.3** (Windows e Linux) sem quebrar o projeto por meses;
3. **Plano de Médio Prazo**: física veicular real, ferramentas de montagem de cenário, sombras/Ray Tracing, pedestres animados e regularização de licenças para publicação.

---

## 1. Revisão Técnica & Correções Importantes

### 1.1. "Usar uma Game Engine pronta" vs. "Converter o jogo atual para Vulkan 1:1"
Esses dois caminhos são **mutuamente exclusivos** — é a primeira decisão estratégica a tomar:

| Critério | Caminho A: Continuar em C++ próprio + Vulkan 1.3 | Caminho B: Migrar para Engine Livre (**Godot 4**, MIT) |
| :--- | :--- | :--- |
| **Aproveitamento do código atual** | **Alto (~80%)**: toda lógica de jogo, editores, áudio (`miniaudio`), terreno, passageiros, câmera e shaders GLSL são reaproveitados. | **Baixo (~15%)**: shaders, água, splatmap de 8 materiais, céu astronômico, editores `F4`/`F5` e UI teriam que ser **reescritos do zero** na arquitetura da Godot. |
| **Controle sobre Vulkan & Ray Tracing** | **Total**: acesso direto a `VK_KHR_ray_query` e `VK_KHR_acceleration_structure` para sombras, AO e reflexos híbridos. | **Limitado**: a Godot 4 já usa Vulkan internamente (*Forward+*), mas **não expõe pipeline de Ray Tracing por hardware** pronto para jogos hoje. |
| **Física, Animação, Sombras e Editor de Cena** | Integração de bibliotecas C++ livres específicas (**Jolt Physics**, **Dear ImGui**, **fastgltf**). Dá mais trabalho de engenharia gráfica, mas sob medida. | Já vêm prontos de fábrica (Jolt nativa no Godot 4.4+, importador glTF/Mixamo, Cascaded Shadow Maps, GI via SDFGI, editor visual completo). |
| **Licença (100% gratuita/livre)** | Bibliotecas MIT / Apache-2.0 / zlib (zero royalties). | Licença **MIT** (100% livre, inclusive comercial, sem royalties). |

> **Recomendação:** Como o objetivo é **manter o jogo funcionando como hoje**, trabalhar com **Vulkan + Ray Tracing** em Windows e Linux e aproveitar os sistemas específicos já prontos (terreno 16-bit do Campus do Vale, splatmaps customizados, áudio pneumático/RPM em `miniaudio`, editores próprios), **continuar em C++ modularizando a própria engine sobre Vulkan 1.3 + bibliotecas livres** é o caminho mais coerente.

---

### 1.2. Substituir [include/matrices.h](include/matrices.h) por GLM: benefícios reais e 3 armadilhas

Usar GLM completo (`glm::translate`, `glm::rotate`, `glm::lookAt`, `glm::perspective`, **`glm::quat`**) melhora a legibilidade, evita *gimbal lock* (via quatérnios para chassi, câmeras e ossos de pedestres) e facilita a integração com motores de física. **Porém, atenção a três pontos:**

1. **Não espere ganho perceptível de FPS com isso:** montar algumas dezenas de matrizes `4x4` na CPU custa microssegundos por frame. O ganho de GLM é **ergonomia, quatérnios e manutenção**, não desempenho bruto de frame rate.
2. **Armadilha de sinais de `near` e `far`:** em [include/matrices.h](include/matrices.h#L256-L287), `Matrix_Perspective` e `Matrix_Orthographic` da disciplina usam planos **negativos** (ex.: `near = -0.1f`, `far = -400.0f` em câmeras e em [src/mirrors.cpp](src/mirrors.cpp)). Já `glm::perspective(fov, aspect, zNear, zFar)` exige **`zNear > 0` e `zFar > 0` estritamente positivos**. Além disso, `Matrix_Translate(x, y, z)` cria uma matriz do zero, enquanto `glm::translate(M, v)` multiplica sobre `M`. Um *find & replace* direto quebraria câmeras, retrovisores, água e raycasting dos editores.
3. **Diferença de coordenadas entre OpenGL e Vulkan:**
   - OpenGL usa profundidade NDC $z \in [-1, 1]$ e eixo $Y$ apontando para cima.
   - Vulkan usa profundidade NDC $z \in [0, 1]$ (exige `#define GLM_FORCE_DEPTH_ZERO_TO_ONE` antes de incluir GLM) e eixo $Y$ de clip-space apontando para baixo (resolvido no Vulkan 1.1+ usando **viewport com altura negativa**, o que preserva o *winding order* `GL_CCW` das malhas e reflexos sem precisar inverter shaders).

---

### 1.3. A realidade da migração OpenGL -> Vulkan no código atual

Hoje o projeto possui **~1.867 chamadas diretas `gl*` espalhadas em 18 de 23 arquivos `.cpp`** (só [src/scene.cpp](src/scene.cpp) tem 6.623 linhas e 481 chamadas OpenGL; [src/water.cpp](src/water.cpp) tem 238; [src/lighting.cpp](src/lighting.cpp) tem 224; [src/menu.cpp](src/menu.cpp) tem 150).

Se o OpenGL for apagado para escrever Vulkan diretamente dentro de `bus.cpp`, `water.cpp`, `passengers.cpp` e `scene.cpp` de uma vez, **o projeto ficará semanas ou meses sem compilar e sem abrir tela**. Em Vulkan não existem *uniforms* globais soltos (`glUniform1f`) nem binding global de textura a qualquer momento.

**Como fazer do jeito certo:**
1. **Usar Vulkan 1.3 Core (`VK_KHR_dynamic_rendering`)**, e **não** tutoriais antigos de Vulkan 1.0. O Vulkan 1.3 eliminou a obrigatoriedade de `VkRenderPass` e `VkFramebuffer`, tornando o porte das passadas de FBO (retrovisores, reflexo/refração da água, MSAA/FXAA e blur do menu) muito mais direto.
2. **Não escrever alocador de memória nem swapchain na mão:** usar a trinca padrão open-source da indústria (licença **MIT**):
   - **`volk`**: loader de ponteiros Vulkan multiplataforma (substitui o `glad`).
   - **`vk-bootstrap`**: inicializa `VkInstance`, GPU, filas e `VkSwapchainKHR` em ~50 linhas (Windows + Linux X11/Wayland, superfície criada pela SDL3).
   - **`VulkanMemoryAllocator` (VMA, da AMD)**: gerencia subalocações de VRAM para buffers e texturas com segurança e performance.
3. **Primeiro isolar o OpenGL em um módulo `Renderer` e migrar *uniforms* soltos para UBOs (`std140`) ainda rodando em OpenGL.** Assim o jogo nunca para de funcionar e os shaders já ficam ~95% compatíveis com o compilador SPIR-V do Vulkan.

---

### 1.4. O que esperar de Ray Tracing em Vulkan

Ativar *Path Tracing* completo em um mapa aberto de `1.93 km × 1.70 km` cheio de árvores com transparência por recorte (*alpha-test* em folhagens custa caro em BVHs de Ray Tracing) derrubaria o desempenho sem um pipeline pesado de *denoising* temporal (SVGF/NRD + *motion vectors*).

O ponto ideal para o *Branquinho* é **Rasterização Híbrida + `VK_KHR_ray_query` (*Inline Ray Tracing*)**:
- Mantém toda a rasterização rápida atual com Disney BRDF, splatmaps e água Beer-Lambert;
- Constrói estruturas de aceleração (`BLAS`/`TLAS`) para o terreno, prédios, postes, ônibus e árvores;
- Dentro do **próprio fragment shader**, dispara `rayQueryEXT` para calcular:
  1. **Sombras solares exatas com penumbra suave** (resolvendo a falta de sombras citada no [README.md](README.md#L106), com fallback para *Cascaded Shadow Maps* em placas sem RT);
  2. **Ambient Occlusion por Ray Tracing (RTAO)** realista debaixo do chassi do ônibus, dentro da cabine do motorista e sob abrigos de parada;
  3. **Reflexos híbridos** nos vidros do ônibus e na represa.

---

### 1.5. Alerta Crítico sobre Licenças Livres nos Assets Atuais

Revisando a seção de créditos do [README.md](README.md#L212-L221), a maior parte está livre (Poly Haven CC0, mapa NASA domínio público, árvores CC-BY-4.0, prédios autorais da dupla, bibliotecas MIT/zlib). **Há 3 itens que exigem atenção antes de distribuir como jogo independente fora da UFRGS:**

1. **Pacote do ônibus e sons derivados de mod do OMSI 2 (`data/branquinho/`):** mods da comunidade OMSI 2 quase nunca têm licença livre para redistribuição em outros jogos ("uso acadêmico" é tolerado em aula, publicação pública não). Será necessário **obter permissão explícita por escrito dos autores originais** ou **substituir gradualmente** por modelagem e gravações próprias / bancos CC0.
2. **Modelos e animações do Mixamo (para pedestres):** a licença da Adobe permite usar personagens/animações exportados dentro de jogos lançados, mas **proíbe redistribuir os arquivos crus como pacote de assets open-source** num repositório Git público. Se o repositório continuar público, mantenha esses binários fora do Git ou use personagens **MakeHuman / MPFB2 (CC0)** + animações livres.
3. **Marca e identidade visual da UFRGS:** para lançamento público oficial, vale consultar a comunicação/SECOM da UFRGS ou manter uma opção configurável de identidade alternativa.

---

## 2. Arquitetura-Alvo e Stack 100% Livre Recomendada

Todas as bibliotecas abaixo possuem licenças permissivas (**MIT**, **Apache-2.0**, **BSD** ou **zlib**), zero custo/royalties e suporte nativo a **Windows e Linux**:

| Subsistema | Hoje | Recomendação Futura | Licença | Por quê? |
| :--- | :--- | :--- | :--- | :--- |
| **Padrão C++ & Build** | C++11 + libs estáticas manuais em `lib/` | **C++20** + CMake (`FetchContent` ou `vcpkg`) | — | Destrava `std::span`, `constexpr` moderno e suporte a bibliotecas atuais no Windows (MinGW/MSVC) e Linux (GCC/Clang). |
| **Gráficos / GPU** | OpenGL 3.3 Core (`glad`) | **Vulkan 1.3** + `volk` + `vk-bootstrap` + `VMA` | MIT | Dynamic Rendering nativo, multiplataforma real e suporte oficial a Ray Tracing (`VK_KHR_ray_query`). |
| **Shaders** | GLSL 330 lido em texto puro | **GLSL 450/460 -> SPIR-V** via `shaderc` / `glslang` | Apache-2.0 | Mantém o **hot-reload na tecla `R`** compilando para SPIR-V em tempo de execução no modo debug. |
| **Matemática** | [include/matrices.h](include/matrices.h) + GLM parcial | **GLM completo** (`quat`, `mat4`, `ZERO_TO_ONE`) | MIT | Quatérnios, transformações limpas e projeção compatível com clip-space do Vulkan. |
| **Física e Veículo** | Cinemática custom em [src/bus.cpp](src/bus.cpp) + [src/collisions.cpp](src/collisions.cpp) | **Jolt Physics** (`WheeledVehicleController`) | MIT | Chassi rígido, câmbio, diferencial, barras anti-rolagem e `HeightFieldShape`. |
| **UI de Ferramentas** | Atalhos de teclado puros (`F4`/`F5`) | **Dear ImGui** + **ImGuizmo** | MIT | Acelera a montagem do cenário (gizmos 3D de mover/girar/escalar, lista visual de props, tuning ao vivo). |
| **Formato de Modelos** | `.obj` / `.mtl` (`tiny_obj_loader`) | **glTF 2.0 / `.glb`** (`fastgltf` ou `cgltf`) | MIT | Hierarquia real (rodas/portas/volante/ponteiros), materiais PBR nativos e **animação skeletal** (pedestres). |
| **Texturas na GPU** | `.png`/`.jpg` descomprimidos em RGBA8 | **KTX2 / BasisU (`BC7`/`BC5`)** | Apache-2.0 | Reduz consumo de VRAM em ~75% e elimina gargalo de carregamento na splash screen. |
| **Áudio e Janela** | `miniaudio` + `GLFW 3.4` | **`SDL3`** (janela, entrada, controles e áudio) | zlib | Inicialmente mantidos; depois da Fase 3 o jogo passou para a SDL3, que cria superfícies Vulkan, traz o gamepad (base para Steam Input e Steam Deck) e o áudio numa única biblioteca. |

---

## 3. Plano de Curto Prazo: Migração 1:1 para Vulkan (Sem Alterar o Jogo)

O objetivo desta etapa é **chegar exatamente ao mesmo jogo de hoje, rodando em Vulkan 1.3 no Windows e no Linux**, sem perder nenhuma funcionalidade e preparando uma arquitetura limpa para o futuro.

```mermaid
flowchart LR
    P0["Fase 0 (2-3 dias)<br/>Destravar C++20, CMake<br/>e limpar legado FCG"] --> P1["Fase 1 (2-3 sem)<br/>Isolar OpenGL em RHI<br/>+ Migrar p/ UBOs"]
    P1 --> P2["Fase 2 (1 sem)<br/>Portar 6 Shaders<br/>p/ GLSL 450 SPIR-V"]
    P2 --> P3["Fase 3 (3-5 sem)<br/>Backend Vulkan 1.3<br/>Paridade Visual 1:1"]
    P3 --> P4["Fase 4 (Médio Prazo)<br/>ImGui, Sombras/RT,<br/>Jolt Physics, glTF"]
```

### Fase 0 — Destravar a Base Pós-Disciplina (2 a 3 dias)
1. **Limpeza das amarras acadêmicas:**
   - Remover [src/correcao.cpp](src/correcao.cpp) e atualizar [agents.md](agents.md) removendo as proibições de GLM, `collisions.cpp` isolado e callbacks obrigatórios.
2. **Modernizar Build Multiplataforma ([CMakeLists.txt](CMakeLists.txt)):**
   - Subir de `CMAKE_CXX_STANDARD 11` para **`20`**.
   - Substituir binários fixos em `lib/` por dependências gerenciadas via CMake (`FetchContent` ou `vcpkg`/`find_package`) + `find_package(Vulkan REQUIRED)`, garantindo build limpo em **Windows (MinGW UCRT64 / MSVC)** e **Linux (GCC / Clang, X11 + Wayland)**.
3. **Migração segura de [include/matrices.h](include/matrices.h) para GLM:**
   - Primeiro reimplementar os helpers de `matrices.h` chamando GLM por baixo (tratando explicitamente a conversão de `near`/`far` negativos para `zNear = std::abs(n)`, `zFar = std::abs(f)`), garantindo zero regressão visual; depois substituir gradualmente nos módulos novos por `glm::mat4` / `glm::quat`.

---

### Fase 1 — Desacoplar o OpenGL e Adotar UBOs (2 a 3 semanas)
*Regra de ouro desta fase: o jogo continua compilando e rodando em OpenGL ao fim de cada dia.*

1. **Quebrar o monólito [src/scene.cpp](src/scene.cpp) (6.623 linhas) e isolar chamadas `gl*`:**
   - Criar uma camada `gfx::` (`src/gfx/`) com handles opacos (`BufferHandle`, `TextureHandle`, `MeshHandle`, `PipelineHandle`, `FramebufferHandle`).
   - Nenhum arquivo de gameplay ([src/bus.cpp](src/bus.cpp), [src/passengers.cpp](src/passengers.cpp), [src/ducks.cpp](src/ducks.cpp), [src/props.cpp](src/props.cpp), [src/menu.cpp](src/menu.cpp)) deve incluir `<glad/glad.h>`: eles apenas preenchem structs de `DrawItem` / `UIQuad` e submetem ao `Renderer`.
   - Já feito: estado de rasterização (blend, depth, cull, máscara de cor) via `gfx::SetBlendMode` / `SetDepthTest` / `SetDepthWrite` / `SetDepthCompare` / `SetCullMode` / `SetColorWrite` (`src/gfx/render_state.cpp`) em todo o jogo; estado por objeto do programa principal via `gfx::Set*` (`src/gfx/object_uniforms.cpp`); buffers, malhas e draws via `gfx::CreateBuffer` / `CreateMesh` / `Draw` / `DrawIndexed` / `MultiDrawIndexed` com handles opacos (`src/gfx/mesh.cpp`), sem nenhum VAO/VBO fora de `src/gfx/`; texturas de conteúdo (terreno, materiais, céu, água, fumaça, UI e fontes) e samplers via `gfx::CreateTexture` / `UpdateTexture` / `CreateSampler` / `BindTexture` (`src/gfx/texture.cpp`); render targets via `gfx::CreateRenderTarget` / `BindRenderTarget` / `Clear` / `SetViewport` / `BlitColor` / `BlitDepth` / `SetColorLayer` (`src/gfx/render_target.cpp`): cena principal (FXAA ou MSAA), reflexo e refração da água, retrovisores, profundidade e oclusão do Sol, blur do menu e bake do atlas de impostores. Depth bias e o recorte da passada de reflexo também passam por `render_state`. Programas de shader via `gfx::CreateProgramFromFiles` (com `#include`) / `UseProgram` / `GetUniformLocation` / `SetUniform` (`src/gfx/program.cpp`) e inicialização/informações do dispositivo via `gfx::InitializeDevice` / `GetDeviceInfo` / `WaitIdle` / `CheckErrors` (`src/gfx/device.cpp`). **Fase 1 concluída:** nenhum arquivo fora de `src/gfx/` inclui `glad.h` ou chama o OpenGL. Os uniforms avulsos que restam (programas de UI e efeitos) devem virar push constants na Fase 2, com `SetUniform` escrevendo no offset do membro obtido por reflexão do SPIR-V. No Vulkan, o estado atual (render state + layout de vértices + topologia da malha) compõe a chave do `VkPipeline` (com cache) do próximo draw.
   - Pendências para o Vulkan anotadas em `include/gfx/mesh.h`: atributos que o shader declara e a malha não fornece (zona nas treelines, matriz por instância nas malhas não instanciadas) precisarão de um buffer neutro; o triângulo de tela cheia do FXAA usa `gl_VertexID` (vira `gl_VertexIndex`).
2. **Converter *uniforms* avulsos em Uniform Buffer Objects (`std140`):**
   - Hoje [src/lighting.cpp](src/lighting.cpp), [src/water.cpp](src/water.cpp) e [src/scene.cpp](src/scene.cpp) fazem centenas de chamadas `glUniform*` por frame. Em Vulkan isso não existe.
   - Agrupar tudo em 3 blocos padronizados em C++ e GLSL:
     - **`FrameUBO` (`set = 0, binding = 0`)**: matrizes `view`, `projection`, `inv_view_proj`, posição da câmera, direção/cor do sol e lua, hora, névoa, array `point_lights[24]`, plano de recorte (`clip_plane`) e tempo.
     - **`WaterUBO` / `TerrainUBO` (`set = 1`)**: parâmetros de `WaterConfig`, `ripples[32]`, `wakes[64]` e parâmetros de splatmap/macro-albedo.
     - **`ObjectPushConstants` (128 bytes)**: `mat4 model`, `int object_id`, `uint material_idx`, `vec4 tint_or_uv_bounds`.

---

### Fase 2 — Preparar os 6 Pares de Shaders para SPIR-V (1 semana)

Os 6 programas de shader em `src/shaders/`:
1. `shader_vertex` / `shader_fragment` (cena principal, terreno PBR 8 materiais, ônibus, vidros, retrovisores)
2. `shader_water_vertex` / `shader_water_fragment`
3. `shader_skybox_vertex` / `shader_skybox_fragment`
4. `shader_smoke_vertex` / `shader_smoke_fragment`
5. `shader_tree_impostor_vertex` / `shader_tree_impostor_fragment`
6. `shader_fxaa_vertex` / `shader_fxaa_fragment` (+ shaders simples 2D de UI/texto/splash/menu)

**Ajustes mecânicos para `#version 450` (Vulkan SPIR-V):**
- Adicionar `layout(location = ...)` explícito em todos os `in`/`out` entre vertex e fragment shaders.
- Adicionar `layout(set = S, binding = B)` em todos os UBOs e `sampler2D`.
- Trocar `gl_InstanceID` (OpenGL) por `gl_InstanceIndex` (Vulkan).
- Integrar `glslc` (offline via CMake) e/ou `libshaderc` (em runtime para manter o **hot-reload na tecla `R`** recriando os `VkPipeline`).

**Decisão: um único fonte GLSL para os dois backends, com o OpenGL mantido em 3.3.** Não vamos subir o backend OpenGL para 4.5 só para ele aceitar o GLSL 450, já que ele será removido quando o Vulkan atingir a paridade. Cada shader continua sendo um único arquivo:
- Os qualificadores exclusivos do Vulkan (`layout(set = S, binding = B)` em blocos e samplers, `layout(push_constant)`, `gl_InstanceIndex` etc.) ficam dentro de `#ifdef VULKAN`, macro que o `glslc` define automaticamente ao compilar para Vulkan.
- O pré-processador de `#include` de `LoadShader` (`src/scene.cpp`) passa a reescrever a linha `#version` conforme o backend (`330 core` no OpenGL, `450` no Vulkan, com `GL_GOOGLE_include_directive` habilitado para o `glslc`).
- No OpenGL os samplers continuam recebendo a unidade de textura por `glUniform1i` e os blocos são ligados pelo nome em `CreateGpuProgram`.

**Fase 2 concluída:** todos os 20 programas do jogo ficam em `src/shaders/` e compilam para OpenGL 3.3 e para Vulkan a partir do mesmo fonte. Além dos 6 pares principais, entram os shaders antes embutidos no C++: UI (um vertex shader de quad comum a painel, imagem e blur do menu, splash, texto e ícones do HUD), glare das luzes, disco/oclusão/god rays do Sol, marcador e seta da parada, overlay do editor e bake dos impostores. `CreateProgramFromSource` foi removido.
- `gfx::LoadShaderSource` (`src/gfx/shader_source.cpp`, sem dependência do OpenGL) expande os `#include` e troca o `#version` pelo do alvo (`330 core` / `450`).
- `src/shaders/include/backend.glsl` define as macros que só valem no Vulkan:
  - `IO_LOCATION(n)` nas variáveis entre estágios;
  - `UNIFORM_BLOCK(b)`: blocos no set 0, com binding igual ao binding point de `gfx/uniform_blocks.h`;
  - `TEXTURE_UNIT(u)`: samplers no set 1, com binding igual à unidade de textura do OpenGL;
  - `VERTEX_INDEX`.
- Os uniforms avulsos viraram push constants sob `#ifdef VULKAN`, com os mesmos nomes:
  - `ObjectConstants` (180 bytes, `src/shaders/include/object_constants.glsl`, espelhado por `gfx::ObjectConstants`), estado por objeto do programa principal;
  - `WaterConstants` (`model` da água);
  - `FxaaConstants` (`u_inv_resolution`);
  - um bloco por programa de UI/efeito (`UiPanelConstants`, `SunRaysConstants`, ...). Quando os dois estágios usam push constants (marcador e seta da parada, bake dos impostores), o mesmo bloco é declarado nos dois arquivos, e a ligação do glslang confere que são iguais.

  Push constants acima de 128 bytes exigem GPU com `maxPushConstantsSize >= 256`, o que vale para as GPUs desktop atuais.
- O alvo CMake `shaders` (parte do build padrão) usa `tools/shader_compiler.cpp`, sobre o glslang 16.7.0 baixado pelo CMake:
  - compila e liga cada par para SPIR-V 1.6 / Vulkan 1.3 em `build/<preset>/shaders/<nome>.{vert,frag}.spv`;
  - confere por reflexão os bindings e tamanhos dos blocos, as unidades dos samplers e os offsets de `ObjectConstants` contra os headers C++.

Ficou para a Fase 3: no backend Vulkan, `SetUniform` escreve no offset do membro do bloco de push constants, obtido por reflexão do SPIR-V. A compilação em tempo de execução para o hot-reload da tecla `R` no Vulkan vai reutilizar `LoadShaderSource` com o glslang na Fase 3.

---

### Fase 3 — Implementar o Backend Vulkan 1.3 com Paridade 1:1 (3 a 5 semanas) ✅

**Andamento (por passos; até a remoção do OpenGL, cada um compilava e rodava nos dois backends):**
1. ✅ **Estrutura e device.**
   - O backend é escolhido na compilação (`BRANQUINHO_GFX_BACKEND=OpenGL|Vulkan`, presets `vulkan-*`, executável em `bin/Vulkan-<Config>/`). Os dois implementam a mesma API `gfx::`, em `src/gfx/opengl/` e `src/gfx/vulkan/`; as partes comuns ficam em `src/gfx/` (`shader_source`, `scene_uniforms`, `mesh_common`).
   - Janela e apresentação passaram para a camada: `gfx::ConfigureWindowHints`, `InitializeDevice(window)`, `Present`, `SetVsync` e `ShutdownDevice` substituem os hints de contexto, `glfwSwapBuffers` e `glfwSwapInterval` em `main.cpp`, `splash.cpp` e `menu.cpp`.
   - O Vulkan carrega o loader pelo volk e cria instância, GPU e device pelo vk-bootstrap (Vulkan 1.3, dynamic rendering, synchronization2, `shaderClipDistance`, anisotropia e 256 bytes de push constants). Ele também cria a swapchain (UNORM, como o framebuffer do OpenGL; FIFO com V-Sync, IMMEDIATE/MAILBOX sem) e mantém 2 quadros em voo. As validation layers ficam ligadas no Debug.
   - O jogo inteiro roda em Vulkan, mas por enquanto só limpa a janela: os demais módulos de `src/gfx/vulkan/` apenas registram os recursos.
2. ✅ **Recursos, pipelines e draws: o jogo inteiro já renderiza em Vulkan.** As capturas batem com as do OpenGL dentro do ruído de animação: menu e menu de pausa praticamente idênticos, e menos de 1% dos pixels diferindo mais de 8 níveis nas cenas de dia, noite e vista lateral (`src/gfx/vulkan/`):
   - **Memória:** VMA. Buffers estáticos e texturas vão por staging num command buffer de uploads enviado antes do quadro.
   - **Buffers dinâmicos:** cópia na CPU com versões por quadro, para manter o "atualiza e desenha" do OpenGL. UBOs vão para a memória temporária do quadro.
   - **Shaders:** compilados em tempo de execução pelo glslang (`gfx::CompileSpirvProgram`, o mesmo código do `shader_compiler`; o recarregamento na tecla `R` funciona). A reflexão monta os layouts dos sets 0/1 e os push constants; `SetUniform` escreve no offset do membro.
   - **Pipelines:** cache de `VkPipeline` pela chave programa + layout de vértices + topologia + blend + máscara de cor + formatos do alvo. Cull, front face, profundidade, depth bias, linha, viewport e scissor são estados dinâmicos do Vulkan 1.3. Os descriptor sets são do quadro, com cache por conteúdo.
   - **Profundidade:** `VK_EXT_depth_clip_control` mantém a faixa `[-1, 1]` do OpenGL, sem mudar as projeções (no lugar das variantes `_ZO` previstas antes). Toda profundidade usa `D32_SFLOAT`.
   - **Orientação:** os alvos offscreen guardam as linhas como o OpenGL, com front face CW. A janela usa viewport com altura negativa. Os blits invertem Y quando necessário.
   - **Equivalências com o OpenGL:**
     - texturas sRGB viram anexo por uma view UNORM, como sem `GL_FRAMEBUFFER_SRGB`;
     - `GenerateMipmaps` depois de `CreateTexture` sem `mipmaps` funciona como o `glGenerateMipmap`, e mips não geradas não são amostradas;
     - atributos ausentes leem `(0, 0, 0, 1)`;
     - unidades sem textura leem preto.
   - **Captura:** `gfx::SaveScreenshotOnNextPresent(caminho)` nos dois backends, para as comparações.
   - **Validation layers:** zero erros no carregamento, menu, jogo, pausa e recarregamento de shaders.
3. ✅ **Profundidade com MSAA, cache em disco e medição de desempenho.**
   - **`BlitDepth` com origem multisample** (refração da água e oclusão do Sol com MSAA): resolve da amostra 0 por uma passada de dynamic rendering vazia (`VK_RESOLVE_MODE_SAMPLE_ZERO_BIT`), seguido da cópia ou do blit de antes. Com MSAA 8x, a água bate com o OpenGL.
   - **Cache em disco** em `shader_cache/`, ao lado do executável e fora do Git; pode ser apagado à vontade:
     - SPIR-V + reflexão de cada programa (`<hash>.prog`), com chave pelo hash do fonte pré-processado, então editar um shader invalida a entrada sozinho;
     - `VkPipelineCache` do driver (`pipelines.bin`).
   - **Medição** (RTX 4060 Ti, 2560×1421, MSAA 8x, sem V-Sync, RelWithDebInfo):

     | | OpenGL | Vulkan |
     |---|---|---|
     | Carregamento até o 1º quadro | 8,55 s | 8,35 s |
     | Cena de dia | 4,70 ms | 4,76 ms |
     | Lago | 4,29 ms | 3,70 ms |
     | Shaders | (driver) | 160 ms sem cache, 3 ms com cache |

     As barreiras amplas (`ALL_COMMANDS`) não pesam hoje; ficam para quando houver gargalo de GPU.
4. ✅ **Verificação cena a cena.**
   - **Por capturas automáticas comparadas com o OpenGL:** menus, dia, noite, vista lateral, lago com e sem MSAA e menu de pausa.
   - **Manualmente:** retrovisores, god rays e oclusão do Sol, faróis à noite, editores F4/F5, splash com fade, redimensionamento e troca de resolução.

   Com a verificação concluída, **o Vulkan passou a ser o backend padrão** (presets `mingw`/`linux` e `-debug`, executável em `bin/<Config>/`), com o OpenGL ainda disponível nos presets `opengl-*`.

   ✅ **Depois disso, o backend OpenGL foi removido:**
   - saíram `src/gfx/opengl/`, `glad`/`KHR`, a opção `BRANQUINHO_GFX_BACKEND`, os presets `opengl-*`, `gfx::GetBackend`/`GetBackendName` e as funções `GetNative*`;
   - os shaders passaram a ser GLSL 450 puros: `include/backend.glsl` e suas macros (`IO_LOCATION`, `UNIFORM_BLOCK`, `TEXTURE_UNIT`, `VERTEX_INDEX`) e os ramos `#ifdef VULKAN` / `#else` deram lugar a `layout(location/set/binding)` e `layout(push_constant)` explícitos, e `gfx::LoadShaderSource` não troca mais o `#version`;
   - o glslang passou a ser dependência obrigatória (compila os shaders em tempo de execução); o alvo `shaders` continua validando as interfaces no build;
   - a API `gfx::` ainda segue o modelo do OpenGL (estado global, "atualiza e desenha", origem embaixo nos alvos offscreen); as convenções do passo 2 continuam valendo.

   Corrigido nesta etapa:
   - **Pincel do editor F5 deslocado:** o editor usava `glfwGetCurrentContext()`, que é nulo no Vulkan, para obter o tamanho da janela.
   - **Engasgo de alguns segundos depois de redimensionar a janela:** os alvos recriados a cada evento só eram liberados quando um quadro terminasse. Agora imagens que a GPU nunca usou, ou cujo último quadro já terminou, são destruídas na hora.
   - **Troca de resolução em tela cheia que voltava ao modo nativo** (também no OpenGL): o "fullscreen exclusive" automático do driver restaurava o modo antigo.
     - **Vulkan:** a swapchain usa `VK_EXT_full_screen_exclusive` com `DISALLOWED`, e o modo do monitor fica só com a GLFW.
     - **OpenGL** e **Vulkan sem a extensão:** não há como desligar esse comportamento, então `ApplyVideoMode` passa pelo modo janela antes de trocar (`gfx::FullscreenModeChangeNeedsWindowedStep`).
     - **Futuro:** o modelo dos jogos atuais é tela cheia sem bordas na resolução nativa, com escala de renderização em vez de troca de modo de vídeo.
5. ✅ **Paridade.** Validada em uma sessão única no build Debug, com as validation layers ligadas:
   - editor de terreno: `UpdateTexture` envia só o retângulo pintado, pela memória temporária do quadro;
   - redimensionamento, alternância janela/tela cheia e troca de resolução em tela cheia;
   - zero erros de validação percorrendo splash, menu, gameplay (lago, retrovisores, faróis, fumaça), troca de anti-aliasing e de qualidade de reflexo/água, editores F4/F5, recarregamento (`R`), pausa e saída pelo menu.

**Fase 3 concluída:** o jogo roda só em Vulkan 1.3, com paridade visual com a versão OpenGL entregue na disciplina.

Com a camada `gfx::` isolada e os shaders em SPIR-V, o backend Vulkan entra em um grafo explícito de passadas por frame:

```mermaid
flowchart TD
    U["Upload Dinâmico (Staging -> GPU)<br/>FrameUBO, Instâncias, Splatmap Edit F5"] --> M["Pass 1: Retrovisores (mirrors.cpp)<br/>2x Offscreen Color+Depth (alternados por frame)"]
    M --> R["Pass 2: Reflexo Planar da Água (water.cpp)<br/>Offscreen 33% + shaderClipDistance"]
    R --> O["Pass 3: Cena Opaca Principal (MSAA ou 1x)<br/>Skybox + Terreno + Props/Árvores + Impostors + Ônibus + Patos"]
    O --> WCopy["Cópia/Resolve de Cor + Depth<br/>p/ Textura de Refração da Água"]
    WCopy --> W["Pass 4: Superfície da Água + Transparências<br/>Malha da Represa + Bus::DrawGlass + Fumaça (SmokeSystem)"]
    W --> AA["Pass 5: Pós-Processamento<br/>Resolve MSAA ou FXAA + Blur do Menu de Pausa"]
    AA --> UI["Pass 6: UI / HUD / Editores F4 & F5<br/>Texto, Splash, Menus, Gizmos -> Swapchain Present"]
```

**Detalhes técnicos específicos do projeto:**
- **Viewport com Y invertido (Vulkan 1.1+):** configurar `VkViewport{ x: 0, y: (float)height, width: (float)width, height: -(float)height, minDepth: 0.0f, maxDepth: 1.0f }`. Isso mantém o sistema de coordenadas e o `frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE` idênticos ao OpenGL.
- **Plano de recorte da água (`gl_ClipDistance[0]` em [src/shaders/shader_vertex.glsl](src/shaders/shader_vertex.glsl#L76)):** habilitar explicitamente `VkPhysicalDeviceFeatures::shaderClipDistance = VK_TRUE` na criação do `VkDevice`.
- **Refração da água + MSAA ([include/water.h](include/water.h#L10), [include/antialiasing.h](include/antialiasing.h)):** encerrar o `vkCmdEndRendering` da cena opaca, fazer barreira de imagem + `vkCmdResolveImage` (se MSAA ativo) ou `vkCmdBlitImage`/`vkCmdCopyImage` para a textura de refração, e reabrir `vkCmdBeginRendering` com `loadOp = VK_ATTACHMENT_LOAD_OP_LOAD` para desenhar água, vidros e fumaça por cima.
- **Editor de Terreno in-game (`F5`, [src/terrain_editor.cpp](src/terrain_editor.cpp)):** usar *ring-buffer* de *staging* mapeado na CPU para enviar `vkCmdCopyBufferToImage` apenas do retângulo (`VkBufferImageCopy`) pintado pelo pincel no splatmap/heightmap naquele frame.
- **Validação contínua:** desenvolver com `VK_LAYER_KHRONOS_validation` ligado em Debug no Windows e no Linux — zero erros de sincronização/barreira antes de avançar de passada.

---

## 4. Plano de Médio Prazo: Transformando em um "Jogo Real"

Assim que o jogo estiver rodando 100% em Vulkan 1.3 (e o backend legado OpenGL for removido), cada pilar pode evoluir em módulos independentes:

### Marco 1 — Produtividade de Cenário: Dear ImGui + ImGuizmo + Texturas KTX2
- Integrar **Dear ImGui** + **ImGuizmo** nos modos `F4` e `F5`: navegador visual de miniaturas dos prédios/props, manipulação 3D com mouse nos eixos X/Y/Z, alinhamento automático de spline para cercas/meios-fios/postes e inspetor em tempo real de materiais/suspensão/água.
- Converter texturas PBR pesadas para **KTX2 (`BC7` para albedo, `BC5` para normais)** com geração offline de mipmaps.

### Marco 2 — Sombras & Primeiros Efeitos de Ray Tracing (`VK_KHR_ray_query`)
- **Base universal (qualquer GPU):** implementar *Cascaded Shadow Maps* (3 ou 4 cascatas) para o Sol/Lua + *Shadow Maps* nos faróis do ônibus à noite.
- **Upgrade Ray Tracing (GPUs RTX / RDNA2+ / Arc):** construir `BLAS` das malhas estáticas e dinâmicas + `TLAS` atualizado por frame, adicionando **Sombras Solares Ray-Traced**, **RTAO** e reflexos híbridos usando `VK_KHR_ray_query` direto nos shaders existentes.

### Marco 3 — Física Veicular Completa com Jolt Physics (MIT)

**Em andamento.** Primeira etapa feita ([src/bus_physics.cpp](src/bus_physics.cpp)): o Jolt 5.7.0 simula o corpo rígido do ônibus, a suspensão e o atrito dos pneus (`WheeledVehicleController` sem trem de força próprio). Decisões desta etapa:
- **Desempenho:** passo fixo de 60 Hz com interpolação da pose e job system de uma thread (com um veículo só não há o que paralelizar). Medido na máquina de desenvolvimento (RelWithDebInfo): ~0,02 ms por passo em média, incluindo o meio-fio, e no máximo ~0,06 ms. Compilado só com SSE4.2.
- **Chão:** as rodas consultam `Collisions::GetDriveableSurfaceHeight` por um `VehicleCollisionTester` próprio, em vez de um `HeightFieldShape`. Assim o degrau do meio-fio, as pontes, os quebra-molas e as edições do F5 continuam com uma fonte única, sem memória nem tempo de carregamento extras.
- **Meio-fio e guarda-corpos:** continuam em `collisions.cpp` (decisão do projeto), aplicados a cada passo sobre a pose do Jolt. A resposta tira da velocidade a parte que entra no obstáculo.
- **Motor e freios:** a curva de potência arcade de `bus.cpp` vira uma força no eixo traseiro; freio e freio de mão são torques nas rodas do Jolt (o freio de mão trava as traseiras).
- **Armadilhas do Jolt encontradas:** (1) com a origem do corpo fora do centro de massa, molas no modo "frequência" ficam com rigidez errada (o Jolt supõe origem = centro de massa), então usamos rigidez/amortecimento explícitos; (2) o "impulso" das barras estabilizadoras entra no solver como velocidade, e valores para a massa de um ônibus lançam a carroceria, então elas ficaram desligadas.

Próximas etapas (abaixo, o plano original):
- Substituir gradualmente a integração manual de [src/bus.cpp](src/bus.cpp) e [src/collisions.cpp](src/collisions.cpp) pelo **Jolt Physics**:
  - Terreno 16-bit (`vale_processed.png`) carregado diretamente num `JPH::HeightFieldShape` (colisão exata em todo o mapa, inclusive fora da pista e sobre quebra-molas).
  - Meios-fios 3D, pontes, paradas, postes e prédios como corpos estáticos no mundo físico.
  - Ônibus simulado com `JPH::WheeledVehicleController`: massa real (variando com os passageiros embarcados de [src/passengers.cpp](src/passengers.cpp)), transferência de peso nas curvas/freadas, barras estabilizadoras e curva de torque do motor **VW 17-230 EOD** sincronizada com o RPM do [src/audio.cpp](src/audio.cpp).
  - Base pronta para tráfego de veículos IA colidindo de verdade nas vias do campus.

### Marco 4 — Pipeline glTF 2.0, Pedestres Animados e Gameplay Completo
- Adotar **glTF 2.0 (`.glb`)** via `fastgltf`:
  - *GPU Skinning* (matrizes de ossos em SSBO no vertex shader) para colocar os **pedestres caminhando nas calçadas e embarcando fisicamente pelas portas** do Branquinho.
  - Articular limpadores de para-brisa, portas sanfonadas, botões do painel, catraca e motorista.
- **Gameplay:** quadro de horários da linha Circular do Vale, pontuação por conforto dos passageiros, clima/chuva dinâmica, tráfego nos horários de pico do RU6 e suporte a volante/gamepad.
- **Regularização final de assets:** substituir/licenciar qualquer malha ou áudio herdado do mod de OMSI 2 por assets 100% próprios ou CC0 antes da publicação.
