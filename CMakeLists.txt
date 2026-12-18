# Este arquivo CMakeLists.txt foi adaptado a partir do projeto castor
# do PET INF/UFRGS (https://github.com/petcomputacaoufrgs/castor-fcg),
# com algumas modificações vindas do arquivo CMakeLists.txt criado
# pelos alunos Luis Melo e Santiago Gonzaga em 2023/1.

# Arquivos fonte C/C++. Inclua nesta lista todos os arquivos que devem
# ser compilados.
set(SOURCES
  # Módulos principais da aplicação
  src/main.cpp          # Ponto de entrada, loop principal (game loop) e callbacks GLFW
  src/scene.cpp         # Gerenciamento de malhas OBJ, VAOs/VBOs, texturas e shaders
  src/camera.cpp        # Câmera orbital (Look-At) e cálculo das matrizes View e Projection
  src/bus.cpp           # Entidade do ônibus Mascarello Gran Midi e composição da matriz Model
  src/bus_materials.cpp # Tabela de materiais do ônibus (cor, brilho, verniz e textura por material)
  src/lighting.cpp      # Dinâmica de iluminação solar (hora do dia), céu e névoa exponencial
  src/skybox.cpp        # Skybox equiretangular HDR dinâmico para ciclo de 24 horas + mapa estelar NASA
  src/antialiasing.cpp  # Alternância em tempo real de Anti-Aliasing (FXAA / MSAA 2x/4x/8x / OFF)
  src/splash.cpp        # Tela de abertura (Splash Screen) escalável com a resolução
  src/collisions.cpp    # Cálculo de colisões entre o ônibus e a pista (AABB2D e BVH)
  src/audio.cpp         # Som do motor (RPM/carga, partida/desligamento) mixado sobre o miniaudio
  src/props.cpp         # Carregamento genérico de props (.obj) e editor 3D em cena
  src/passengers.cpp    # Sistema de fluxo, embarque e desembarque de passageiros nas paradas
  src/terrain_editor.cpp # Editor de terreno e ruas in-game (F5)
  src/water.cpp         # Renderização de água estilo Star Fox Adventures (refração, Beer-Lambert, reflexo, ripples)
  src/particles.cpp     # Sistema de partículas de fumaça dos pneus e escapamento (Option A + C)
  src/mirrors.cpp       # Retrovisores externos com câmera traseira fixa renderizada em FBO (opção B)
  src/ducks.cpp         # Patos nadando em rotas de Bézier cúbica na represa (interagem com os ripples da água)
  src/menu.cpp          # Menu inicial, menu em jogo (pause) com blur e tela de configurações
  src/config.cpp        # Persistência de configurações em Documentos/Branquinho/settings.cfg

  # Camada gráfica (gfx::), parte comum aos backends
  src/gfx/shader_source.cpp  # Leitura dos shaders de arquivo (#include e #version por backend)
  src/gfx/scene_uniforms.cpp # Blocos de câmera e de cena (CameraBlock, SceneBlock) montados na CPU
  src/gfx/mesh_common.cpp    # Matrizes por instância (Mat4Attributes) e quad dinâmico de UI

  # Utilitários
  src/textrendering.cpp # Renderização de texto e métricas de desempenho (FPS) no HUD

  # Bibliotecas auxiliares de terceiros (Third-party)
  src/tiny_obj_loader.cpp # Parser de arquivos de geometria 3D (.obj) e materiais (.mtl)
  src/stb_image.cpp       # Carregamento e descompressão de arquivos de imagem de textura
  src/miniaudio.c         # Saída de áudio multiplataforma e decodificação de .wav (miniaudio)
)

# Implementação de cada backend da camada gfx:: (mesma API em include/gfx/).
set(GFX_OPENGL_SOURCES
  src/gfx/opengl/device.cpp          # Contexto da GLFW, GLAD, apresentação e informações da GPU
  src/gfx/opengl/uniform_buffer.cpp  # Uniform buffers (UBOs) ligados aos binding points
  src/gfx/opengl/object_uniforms.cpp # Estado por objeto (model, material, tint) do programa principal
  src/gfx/opengl/render_state.cpp    # Estado de rasterização (blend, depth, cull) usado por todo o jogo
  src/gfx/opengl/mesh.cpp            # Buffers de GPU, malhas (layout de vértices) e chamadas de draw
  src/gfx/opengl/texture.cpp         # Texturas, samplers e unidades de textura
  src/gfx/opengl/render_target.cpp   # Alvos de renderização (framebuffers), clears e cópias entre alvos
  src/gfx/opengl/program.cpp         # Programas de shader e uniforms avulsos
  src/glad.c                         # Loader de ponteiros de funções da API OpenGL 3.3 Core Profile
)
set(GFX_VULKAN_SOURCES
  src/gfx/vulkan/device.cpp          # Instância, device, swapchain, quadros em voo e validation layers
  src/gfx/vulkan/uniform_buffer.cpp  # Uniform buffers (UBOs)
  src/gfx/vulkan/object_uniforms.cpp # Estado por objeto (push constants ObjectConstants)
  src/gfx/vulkan/render_state.cpp    # Estado de rasterização (parte da chave do VkPipeline)
  src/gfx/vulkan/mesh.cpp            # Buffers, malhas e draws
  src/gfx/vulkan/texture.cpp         # Texturas e samplers
  src/gfx/vulkan/render_target.cpp   # Alvos de renderização, clears e cópias
  src/gfx/vulkan/program.cpp         # Programas compilados pelo glslang em tempo de execução, push constants
  src/gfx/vulkan/pipeline.cpp        # Cache de VkPipeline, descriptor sets e gravação dos draws
  src/gfx/vulkan/vma.cpp             # Implementação do Vulkan Memory Allocator
  src/gfx/spirv_compiler.cpp         # GLSL -> SPIR-V + reflexão (glslang), comum com tools/shader_compiler
)

cmake_minimum_required(VERSION 3.20)

project(branquinho_simulator VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD          20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS        OFF)

# Backend gráfico (ROADMAP_VULKAN.md, Fase 3). Os dois implementam a mesma API
# gfx:: (include/gfx/). O Vulkan é o padrão; o OpenGL 3.3 continua disponível
# (presets opengl-*) até ser removido.
set(BRANQUINHO_GFX_BACKEND "Vulkan" CACHE STRING "Backend gráfico: Vulkan (padrão) ou OpenGL")
set_property(CACHE BRANQUINHO_GFX_BACKEND PROPERTY STRINGS Vulkan OpenGL)
if(BRANQUINHO_GFX_BACKEND STREQUAL "Vulkan")
  list(APPEND SOURCES ${GFX_VULKAN_SOURCES})
  set(BIN_PREFIX "")
elseif(BRANQUINHO_GFX_BACKEND STREQUAL "OpenGL")
  list(APPEND SOURCES ${GFX_OPENGL_SOURCES})
  set(BIN_PREFIX "OpenGL-") # bin/OpenGL-<Config>/ (mesma profundidade de bin/<Config>/)
else()
  message(FATAL_ERROR "BRANQUINHO_GFX_BACKEND deve ser OpenGL ou Vulkan (recebido: ${BRANQUINHO_GFX_BACKEND})")
endif()
message(STATUS "Backend gráfico: ${BRANQUINHO_GFX_BACKEND}")

# O executável precisa ficar dois níveis abaixo da raiz (carrega ../../data e ../../src/shaders).
if(WIN32)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG          "${PROJECT_SOURCE_DIR}/bin/${BIN_PREFIX}Debug")
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE        "${PROJECT_SOURCE_DIR}/bin/${BIN_PREFIX}Release")
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${PROJECT_SOURCE_DIR}/bin/${BIN_PREFIX}RelWithDebInfo")
elseif(UNIX)
  if(BIN_PREFIX)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/bin/Linux-OpenGL")
  else()
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/bin/Linux")
  endif()
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug)
endif()
message(STATUS "Build type: ${CMAKE_BUILD_TYPE} (altere com -DCMAKE_BUILD_TYPE={Release, Debug, RelWithDebInfo})")

set(EXECUTABLE_NAME main)

# Verifica se todos os arquivos fonte estão presentes no diretório
# atual. Se não estão, avisa sobre CMakeLists mal configurado.
foreach(source_file IN LISTS SOURCES)
  if(NOT EXISTS ${PROJECT_SOURCE_DIR}/${source_file})
    message(FATAL_ERROR "
O arquivo ${PROJECT_SOURCE_DIR}/${source_file} não existe.
Por favor, atualize a lista de arquivos fonte no arquivo CMakeLists.txt.")
  endif()
endforeach()

# =============================================================================
# Dependências de terceiros
#
# Por padrão GLFW e GLM são baixados (versões e hashes fixos) e compilados junto
# com o projeto em build/<preset>/_deps, sem binários versionados no repositório.
# Com -DBRANQUINHO_USE_SYSTEM_DEPS=ON são usados os pacotes instalados no sistema
# (ex.: pacman/apt/vcpkg) via find_package.
# =============================================================================
option(BRANQUINHO_USE_SYSTEM_DEPS "Usa GLFW/GLM instalados no sistema em vez de baixá-los" OFF)

if(BRANQUINHO_USE_SYSTEM_DEPS)
  find_package(glfw3 3.4 CONFIG REQUIRED)
  find_package(glm CONFIG REQUIRED)
else()
  include(FetchContent)
  if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW) # timestamps dos arquivos extraídos = hora da extração
  endif()

  # GLFW 3.4 (zlib)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)
  if(UNIX AND NOT APPLE)
    # Wayland exige wayland-scanner + headers de desenvolvimento; sem eles,
    # compila só com X11 (que também roda no XWayland).
    find_program(WAYLAND_SCANNER_EXECUTABLE wayland-scanner)
    if(NOT WAYLAND_SCANNER_EXECUTABLE)
      message(STATUS "wayland-scanner não encontrado: GLFW será compilada apenas com X11")
      set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
    endif()
  endif()
  FetchContent_Declare(glfw
    URL      https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip
    URL_HASH SHA256=b5ec004b2712fd08e8861dc271428f048775200a2df719ccf575143ba749a3e9
  )

  # GLM 1.0.1 (MIT), apenas headers. SOURCE_SUBDIR inexistente evita rodar o
  # CMakeLists do GLM (só precisamos do diretório de includes).
  FetchContent_Declare(glm
    URL      https://github.com/g-truc/glm/archive/refs/tags/1.0.1.zip
    URL_HASH SHA256=09c5716296787e1f7fcb87b1cbdbf26814ec1288ed6259ccd30d5d9795809fa5
    SOURCE_SUBDIR _sem_cmake
  )

  FetchContent_MakeAvailable(glfw glm)

  add_library(glm_headers INTERFACE)
  target_include_directories(glm_headers SYSTEM INTERFACE ${glm_SOURCE_DIR})
  add_library(glm::glm ALIAS glm_headers)
endif()

# =============================================================================
# Shaders -> SPIR-V (Fase 2 do ROADMAP_VULKAN.md)
#
# Os shaders de src/shaders/ têm um único fonte para OpenGL 3.3 e Vulkan. O alvo
# "shaders" (parte do build padrão) compila cada par vertex/fragment para SPIR-V
# com o glslang em build/<preset>/shaders/ e confere as interfaces (locations,
# set/binding dos blocos e samplers, push constants) contra os headers C++.
# O jogo em OpenGL não usa esses arquivos; o build falha se um shader deixar de
# compilar para Vulkan. O glslang 16.7.0 (BSD/MIT/Apache-2.0) é baixado e
# compilado na primeira configuração (alguns minutos); com
# BRANQUINHO_USE_SYSTEM_DEPS=ON usa o pacote do sistema (ex.: glslang-dev).
# =============================================================================
option(BRANQUINHO_BUILD_SPIRV "Compila os shaders para SPIR-V (Vulkan) durante o build" ON)

# O glslang também é usado pelo backend Vulkan em tempo de execução (compila os
# shaders ao carregar o jogo e no recarregamento da tecla R).
if(BRANQUINHO_BUILD_SPIRV OR BRANQUINHO_GFX_BACKEND STREQUAL "Vulkan")
  if(BRANQUINHO_USE_SYSTEM_DEPS)
    find_package(glslang CONFIG REQUIRED)
  else()
    set(ENABLE_OPT               OFF CACHE BOOL "" FORCE) # sem spirv-opt (dispensa o SPIRV-Tools)
    set(ENABLE_HLSL              OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES  OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS            OFF CACHE BOOL "" FORCE)
    set(GLSLANG_ENABLE_INSTALL   OFF CACHE BOOL "" FORCE)
    set(BUILD_EXTERNAL           OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glslang
      URL      https://github.com/KhronosGroup/glslang/archive/refs/tags/16.7.0.zip
      URL_HASH SHA256=f16362de0b23b8e9f5fa14f68847fdb0f70184c125347b291bbfaedcc70e7ff3
    )
    FetchContent_MakeAvailable(glslang)
  endif()
endif()

if(BRANQUINHO_BUILD_SPIRV)

  add_executable(shader_compiler tools/shader_compiler.cpp src/gfx/shader_source.cpp src/gfx/spirv_compiler.cpp)
  target_include_directories(shader_compiler PRIVATE ${PROJECT_SOURCE_DIR}/include)
  target_link_libraries(shader_compiler PRIVATE
    glslang::glslang
    glslang::SPIRV
    glslang::glslang-default-resource-limits
    glm::glm
  )
  # Ferramenta de build: fica em build/<preset>/tools, fora de bin/.
  set_target_properties(shader_compiler PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tools)
  foreach(config Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER ${config} config_upper)
    set_target_properties(shader_compiler PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${config_upper} ${CMAKE_BINARY_DIR}/tools)
  endforeach()
  if(MINGW)
    target_link_options(shader_compiler PRIVATE -static)
  endif()

  # nome  vertex  fragment
  set(SHADER_PROGRAMS
    scene              shader_vertex.glsl                    shader_fragment.glsl
    water              shader_water_vertex.glsl              shader_water_fragment.glsl
    skybox             shader_skybox_vertex.glsl             shader_skybox_fragment.glsl
    smoke              shader_smoke_vertex.glsl              shader_smoke_fragment.glsl
    tree_impostor      shader_tree_impostor_vertex.glsl      shader_tree_impostor_fragment.glsl
    fxaa               shader_fxaa_vertex.glsl               shader_fxaa_fragment.glsl
    tree_impostor_bake shader_tree_impostor_bake_vertex.glsl shader_tree_impostor_bake_fragment.glsl
    light_glare        shader_screen_quad_vertex.glsl        shader_light_glare_fragment.glsl
    sun_disc           shader_sun_disc_vertex.glsl           shader_sun_disc_fragment.glsl
    sun_occlusion      shader_screen_quad_vertex.glsl        shader_sun_occlusion_fragment.glsl
    sun_rays           shader_screen_quad_vertex.glsl        shader_sun_rays_fragment.glsl
    stop_marker        shader_stop_marker_vertex.glsl        shader_stop_marker_fragment.glsl
    stop_arrow         shader_stop_arrow_vertex.glsl         shader_stop_arrow_fragment.glsl
    editor_overlay     shader_editor_overlay_vertex.glsl     shader_editor_overlay_fragment.glsl
    ui_panel           shader_ui_quad_vertex.glsl            shader_ui_panel_fragment.glsl
    ui_texture         shader_ui_quad_vertex.glsl            shader_ui_texture_fragment.glsl
    ui_blur            shader_ui_quad_vertex.glsl            shader_ui_blur_fragment.glsl
    splash             shader_ui_quad_vertex.glsl            shader_splash_fragment.glsl
    text               shader_ui_quad_vertex.glsl            shader_text_fragment.glsl
    hud_badge          shader_ui_quad_vertex.glsl            shader_hud_badge_fragment.glsl
  )

  set(SHADER_DIR ${PROJECT_SOURCE_DIR}/src/shaders)
  set(SPIRV_DIR  ${CMAKE_BINARY_DIR}/shaders)
  file(GLOB SHADER_SOURCES CONFIGURE_DEPENDS ${SHADER_DIR}/*.glsl ${SHADER_DIR}/include/*.glsl)

  set(SPIRV_OUTPUTS)
  set(SPIRV_ARGS)
  list(LENGTH SHADER_PROGRAMS shader_list_length)
  math(EXPR shader_last "${shader_list_length} - 1")
  foreach(i RANGE 0 ${shader_last} 3)
    math(EXPR i_vs "${i} + 1")
    math(EXPR i_fs "${i} + 2")
    list(GET SHADER_PROGRAMS ${i}    shader_name)
    list(GET SHADER_PROGRAMS ${i_vs} shader_vs)
    list(GET SHADER_PROGRAMS ${i_fs} shader_fs)
    list(APPEND SPIRV_ARGS ${shader_name} ${SHADER_DIR}/${shader_vs} ${SHADER_DIR}/${shader_fs})
    list(APPEND SPIRV_OUTPUTS ${SPIRV_DIR}/${shader_name}.vert.spv ${SPIRV_DIR}/${shader_name}.frag.spv)
  endforeach()

  add_custom_command(
    OUTPUT  ${SPIRV_OUTPUTS}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SPIRV_DIR}
    COMMAND shader_compiler ${SPIRV_DIR} ${SPIRV_ARGS}
    DEPENDS shader_compiler ${SHADER_SOURCES}
    COMMENT "Compilando shaders para SPIR-V (Vulkan)"
    VERBATIM
  )
  add_custom_target(shaders ALL DEPENDS ${SPIRV_OUTPUTS})
endif()

# =============================================================================
# Dependências do backend Vulkan
#
# Não é preciso o Vulkan SDK para compilar: Vulkan-Headers, volk (carrega a
# vulkan-1.dll / libvulkan.so do driver em tempo de execução, sem biblioteca de
# importação) e vk-bootstrap (instância, seleção da GPU e swapchain) são baixados
# com versões fixas. O SDK (LunarG no Windows; vulkan-validationlayers no Linux)
# só é necessário para as validation layers, ligadas automaticamente no Debug.
# O Vulkan Memory Allocator (VMA) gerencia a memória das imagens e buffers.
# =============================================================================
if(BRANQUINHO_GFX_BACKEND STREQUAL "Vulkan")
  if(BRANQUINHO_USE_SYSTEM_DEPS)
    find_package(VulkanHeaders CONFIG REQUIRED)
    find_package(volk CONFIG REQUIRED)
    find_package(vk-bootstrap CONFIG REQUIRED)
    find_package(VulkanMemoryAllocator CONFIG REQUIRED)
  else()
    # Vulkan-Headers 1.4.370 (Apache-2.0 / MIT)
    FetchContent_Declare(VulkanHeaders
      URL      https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-1.4.370.0.zip
      URL_HASH SHA256=fb72bd3129c0c6618b69e997c9bbd2fb5482fe056933beee256575c2ebde72c8
    )
    FetchContent_MakeAvailable(VulkanHeaders)

    # volk 1.4.370 (MIT)
    set(VOLK_PULL_IN_VULKAN ON  CACHE BOOL "" FORCE)
    set(VOLK_INSTALL        OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(volk
      URL      https://github.com/zeux/volk/archive/refs/tags/vulkan-sdk-1.4.370.0.zip
      URL_HASH SHA256=0b30e9282d39ec23d70947cf7a138c5304057c6dabd876972ef2a4d093a66815
    )

    # vk-bootstrap 1.4.370 (MIT), sobre os mesmos Vulkan-Headers
    set(VK_BOOTSTRAP_TEST    OFF CACHE BOOL "" FORCE)
    set(VK_BOOTSTRAP_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(vk-bootstrap
      URL      https://github.com/charles-lunarg/vk-bootstrap/archive/refs/tags/v1.4.370.zip
      URL_HASH SHA256=aa76ee389189aa9b8fd203e2daf9106b4c9057b55387e2a7a8ce2a02056ed7da
    )

    # Vulkan Memory Allocator 3.5.0 (MIT), só headers
    set(VMA_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(VulkanMemoryAllocator
      URL      https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/archive/refs/tags/v3.5.0.zip
      URL_HASH SHA256=9674db0a02fa45a55894c1d277d8474a4e0064459dc8b44afbbe83ce0a0dda46
    )
    FetchContent_MakeAvailable(volk vk-bootstrap VulkanMemoryAllocator)
  endif()
endif()

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
if(BRANQUINHO_GFX_BACKEND STREQUAL "OpenGL")
  find_package(OpenGL REQUIRED)
endif()

# =============================================================================
# Executável
# =============================================================================
add_executable(${EXECUTABLE_NAME} ${SOURCES})
target_compile_definitions(${EXECUTABLE_NAME} PRIVATE GLFW_INCLUDE_NONE)

# O gerador "MinGW/Unix Makefiles" só cria bin/<Config>/ ao configurar; se a pasta for apagada
# depois (limpeza manual), o link falharia com "cannot open output file". Recria antes de linkar.
add_custom_command(TARGET ${EXECUTABLE_NAME} PRE_LINK
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${EXECUTABLE_NAME}>"
  VERBATIM
)
target_include_directories(${EXECUTABLE_NAME} BEFORE PRIVATE ${PROJECT_SOURCE_DIR}/include)

target_link_libraries(${EXECUTABLE_NAME} PRIVATE
  glfw
  glm::glm
  Threads::Threads
  ${CMAKE_DL_LIBS}
)
if(BRANQUINHO_GFX_BACKEND STREQUAL "Vulkan")
  # VK_NO_PROTOTYPES: as funções vêm do volk (volkLoadInstance/volkLoadDevice).
  target_compile_definitions(${EXECUTABLE_NAME} PRIVATE VK_NO_PROTOTYPES)
  target_link_libraries(${EXECUTABLE_NAME} PRIVATE
    Vulkan::Headers volk::volk vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator
    glslang::glslang glslang::SPIRV glslang::glslang-default-resource-limits)
else()
  target_link_libraries(${EXECUTABLE_NAME} PRIVATE OpenGL::GL)
endif()

# Embute a biblioteca padrão C++ e o runtime do GCC no executável. No Windows
# isso evita carregar um libstdc++-6.dll incompatível de outro MinGW no PATH
# (ex.: o do Git for Windows): com -static, libstdc++, libgcc e libwinpthread
# entram no .exe e só as DLLs do sistema (opengl32, gdi32, ...) ficam dinâmicas.
# No Linux evita depender da versão da libstdc++ instalada na distro.
if(MINGW)
  target_link_options(${EXECUTABLE_NAME} PRIVATE -static)
elseif(UNIX AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_link_options(${EXECUTABLE_NAME} PRIVATE -static-libstdc++ -static-libgcc)
endif()

if(WIN32)
  target_link_libraries(${EXECUTABLE_NAME} PRIVATE gdi32 shell32)
elseif(UNIX)
  target_compile_options(${EXECUTABLE_NAME} PRIVATE -Wall -Wno-unused-function)
  find_library(MATH_LIBRARY m)
  if(MATH_LIBRARY)
    target_link_libraries(${EXECUTABLE_NAME} PRIVATE ${MATH_LIBRARY})
  endif()

  add_custom_target(run
    COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_RUNTIME_OUTPUT_DIRECTORY} ./main
    DEPENDS ${EXECUTABLE_NAME}
    USES_TERMINAL
  )
endif()
