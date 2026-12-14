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
  src/bus_replay.cpp    # Gravação e reprodução de rotas dirigidas (Record & Replay)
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

  # Infraestrutura da disciplina e utilitários
  src/correcao.cpp      # Callback mandatório para testes automatizados da disciplina (não alterar)
  src/textrendering.cpp # Renderização de texto e métricas de desempenho (FPS) no HUD

  # Bibliotecas auxiliares de terceiros (Third-party)
  src/tiny_obj_loader.cpp # Parser de arquivos de geometria 3D (.obj) e materiais (.mtl)
  src/stb_image.cpp       # Carregamento e descompressão de arquivos de imagem de textura
  src/glad.c              # Loader de ponteiros de funções da API OpenGL 3.3 Core Profile
  src/miniaudio.c         # Saída de áudio multiplataforma e decodificação de .wav (miniaudio)
)

cmake_minimum_required(VERSION 3.10)

project(branquinho_simulator VERSION 1.0.0)

set(CMAKE_CXX_STANDARD          11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS        OFF)

if(WIN32)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG          "${PROJECT_SOURCE_DIR}/bin/Debug")
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE        "${PROJECT_SOURCE_DIR}/bin/Release")
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${PROJECT_SOURCE_DIR}/bin/RelWithDebInfo")
elseif(UNIX)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/bin/Linux")
endif()

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()
message(STATUS
  "Build type: ${CMAKE_BUILD_TYPE}

               Change the build type on the command line with

                   -DCMAKE_BUILD_TYPE=type

               for type in {Release, Debug, RelWithDebInfo}.
")

set(EXECUTABLE_NAME main)

# Verifica se todos os arquivos fonte estão presentes no diretório
# atual. Se não estão, avisa sobre CMakeLists mal configurado.
foreach(source_file IN LISTS SOURCES)
  if(NOT EXISTS ${PROJECT_SOURCE_DIR}/${source_file})
    message(FATAL_ERROR "
O arquivo ${PROJECT_SOURCE_DIR}/${source_file} não existe.
Por favor, atualize a lista de arquivos fonte no arquivo CMakeLists.txt.")
    break()
  endif()
endforeach()

add_executable(${EXECUTABLE_NAME} ${SOURCES})
target_compile_definitions(${EXECUTABLE_NAME} PRIVATE GLFW_INCLUDE_NONE)

target_include_directories(${EXECUTABLE_NAME} BEFORE PRIVATE ${PROJECT_SOURCE_DIR}/include)

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

if(WIN32)

  if(MINGW)

    # Aqui tentamos descobrir qual libc do Widows está sendo usada
    # pelo compilador MinGW: msvcrt (antiga) ou ucrt (nova). Também
    # diferenciamos entre um compilador 32-bits (antigo) ou 64-bits.
    # Para isso, buscamos pela ocorrência de algumas strings
    # específicas no output do comando "-v" do GCC, que lista os
    # parâmetros de configuração do compilador.
    # TODO: Testar com compilador llvm/clang.
    execute_process(
      COMMAND ${CMAKE_CXX_COMPILER} "-v"
      ERROR_VARIABLE  COMPILER_VERSION_OUTPUT
      RESULT_VARIABLE COMPILER_VERSION_RESULT
    )

    if (COMPILER_VERSION_RESULT EQUAL 0)
      # NOTE: É importante que o primeiro teste seja buscando pela
      # string ucrt64 no output do compilador, pois a string "mingw64"
      # sempre aparece no output (mesmo quando ucrt64 é a libc utilizada).
      if (COMPILER_VERSION_OUTPUT MATCHES "ucrt64")
        set(LIBGLFW ${PROJECT_SOURCE_DIR}/lib/ucrt-64/libglfw3.a)
      elseif (COMPILER_VERSION_OUTPUT MATCHES "mingw64")
        set(LIBGLFW ${PROJECT_SOURCE_DIR}/lib/mingw-64/libglfw3.a)
      else()
        set(LIBGLFW ${PROJECT_SOURCE_DIR}/lib/mingw-32/libglfw3.a)
      endif()
    else()
      message(FATAL_ERROR "Failed to get MinGW compiler version.")
    endif()

  elseif(MSVC)
    set(LIBGLFW ${PROJECT_SOURCE_DIR}/lib/vc2022/glfw3.lib)
  else()
    message(FATAL_ERROR "This CMakeLists.txt file only supports MINGW or MSVC toolchain on Windows.")
  endif()

  message(STATUS "LIBGLFW = ${LIBGLFW}")

  target_link_libraries(${EXECUTABLE_NAME} ${LIBGLFW} ${CMAKE_THREAD_LIBS_INIT} gdi32 opengl32 shell32)

elseif(UNIX)

  target_compile_options(${EXECUTABLE_NAME} PRIVATE -Wall -Wno-unused-function)

  # Add custom target for 'run'
  add_custom_target(run
      COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_RUNTIME_OUTPUT_DIRECTORY} ./main
      DEPENDS main
      USES_TERMINAL
  )

  find_package(OpenGL REQUIRED)
  find_package(X11 REQUIRED)
  find_library(MATH_LIBRARY m)
  target_link_libraries(${EXECUTABLE_NAME}
    ${CMAKE_DL_LIBS}
    ${MATH_LIBRARY}
    ${PROJECT_SOURCE_DIR}/lib/linux/libglfw3.a
    ${CMAKE_THREAD_LIBS_INIT}
    ${OPENGL_LIBRARIES}
    ${X11_LIBRARIES}
    ${X11_Xrandr_LIB}
    ${X11_Xcursor_LIB}
    ${X11_Xinerama_LIB}
  )

endif()
