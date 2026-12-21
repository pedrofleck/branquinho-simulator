# Branquinho: Rota do Vale

Simulador do ônibus circular da UFRGS ("Branquinho"), desenvolvido como trabalho final da disciplina INF01047 (Computação Gráfica e Visualização I - UFRGS).

O projeto foi baseado no template oficial da disciplina, [cgvis-inf-ufrgs/cgvis-base-trabalho-final](https://github.com/cgvis-inf-ufrgs/cgvis-base-trabalho-final).

Nesse simulador, o usuário pode assumir a direção de um GranVia 2005 pintado de branco e adesivado com a identidade da UFRGS, conhecido carinhosamente, pelos alunos, como "Branquinho", que faz o transporte gratuito dos alunos pelo Campus do Vale. O cenário inteiro foi baseado em mapeamento de altura real e representa toda a rota real que o ônibus faz. Conta, também, com iluminação global de alta fidelidade, skybox com sol, lua e estrelas baseados na posição em tempo real de acordo com a posição geográfica do Campus do Vale. O jogador deve seguir o caminho de paradas real (com indicador visual de onde seguir e paradas), parar quando pedestres quiserem subir ou descer e evitar colisões com o meio fio e outros veículos (a ser implementado), os passageiros seguem uma "IA" na qual certas paradas têm maior ou menor demanda dependendo do horário e da demanda real observada no campus.

O jogo foi feito com muito trabalho manual, mas, contou com o uso de IAs generativas (Gemini e Claude) para auxílio técnico, bem como escrita de parte significativa do código, seguindo guidelines que podem ser conferidas em [agents.md](agents.md), bem como os prompts realizados durante o desenvolvimento em [prompts.md](prompts.md). A IA foi de grande ajuda, tanto para auxílio e entendendimento quanto desenvolvimento de código por meio do uso de agentes, creio que boa parte do jogo poderia ser feita somente com uso de IA, mas, ainda, boa parte do teste, noção artística e visual, bem como montagem de cenário ainda dependem muito de trabalho manual. A IA também demonstrou pouca preocupação com o desempenho do jogo após implementar funções (este problema, porém, poderia ter sido contornado com mais testagem automática e "rédeas mais curtas" nessa questão em relação ao `agents.md`).

![Screenshot 1](images/screenshots/screen1.png)
![Screenshot 2](images/screenshots/screen2.png)
![Screenshot 3](images/screenshots/screen3.png)
![Screenshot 4](images/screenshots/screen4.png)

## Trailer do jogo
[![Branquinho: Rota do Vale](https://img.youtube.com/vi/chEOUTzTcY0/hqdefault.jpg)](https://www.youtube.com/watch?v=chEOUTzTcY0)

## Controles

### Gameplay
- **W/A/S/D:** direção, aceleração, freio e ré.
- **Espaço:** puxa/solta o freio de mão (segurar enquanto acelera faz *burnout*).
- **E:** liga ou desliga o motor do ônibus.
- **L:** liga ou desliga o farol principal (com o motor ligado).
- **P:** pisca a luz alta (toque curto) ou trava ligada/desligada (segurar).
- **1 / 2 / 3:** pisca à esquerda (`1`), pisca-alerta (`2`) e pisca à direita (`3`).
- **C:** alterna o modo de câmera (`Orbit` → `Bumper` → `Driver`).
- **/:** exibe ou oculta a seta 3D verde de navegação até a próxima parada.
- **M:** ativa ou desativa o mudo do áudio.
- **T:** alterna o modo de passagem do tempo (Normal, Tempo Real e Livre).
- **J / K:** retrocede (`J`) ou avança (`K`) a hora do dia em 15 minutos no modo Livre.
- **V:** ativa ou desativa o V-Sync.
- **Esc:** abre o menu de pausa (ou volta/fecha o menu).
- **Alt + Enter:** alterna entre tela cheia (do tipo escolhido no menu: sem borda ou exclusiva) e modo janela.
- **Shift + Esc / Alt + F4:** fecha o jogo imediatamente.

### Controle (Xbox e genéricos)
Lidos pela SDL3. Controles de Xbox, PlayStation, Switch Pro e os demais reconhecidos pela SDL usam o layout abaixo, pela posição dos botões (A = botão de baixo, B = da direita, X = da esquerda, Y = de cima); podem ser conectados com o jogo aberto. Joysticks sem mapeamento usam um layout genérico (eixos 0/1 e 2/3 como analógicos, 4/5 como gatilhos, botões na ordem A, B, X, Y, LB, RB, LT, RT, Back, Start, L3, R3). Mapeamentos extras podem ser colocados em `data/input/gamecontrollerdb.txt` (formato do SDL_GameControllerDB).

- **RT / LT:** acelerador e freio analógicos (em ré, `LT` acelera para trás e `RT` freia), como `W`/`S`.
- **Analógico esquerdo:** direção analógica.
- **Analógico direito:** gira a câmera (`Orbit` e `Driver`); **R3** recentraliza.
- **D-pad ← / →:** afasta ou aproxima a câmera (zoom).
- **A:** freio de mão (`Espaço`). **B:** farol principal (`L`). **X:** luz alta (`P`). **Y:** câmera (`C`).
- **LB / RB:** pisca à esquerda / à direita. **D-pad ↓:** pisca-alerta. **D-pad ↑:** seta de navegação.
- **Back / View:** liga ou desliga o motor (`E`). **Start / Menu:** menu de pausa.
- **Nos menus:** D-pad ou analógico esquerdo navegam, `A` confirma e `B` volta.

### Debug e edição
*(Requerem o Modo Debug ativado nas configurações para `F3`–`F12`, `O` e `R`.)*

- **F3:** recarrega `props.txt`, `lightpoles.txt` e `trees.txt` do disco e sincroniza as paradas.
- **F4:** abre ou fecha o Editor 3D de Props.
- **F5:** abre ou fecha o Editor de Terreno e Ruas.
- **F6 / F7 / F8:** alterna o alcance das árvores 3D (reduzido, padrão ou 100% sem *culling*).
- **F9:** exibe ou oculta os IDs flutuantes dos postes e props.
- **F10:** alterna o terreno entre o modo jogável (PBR) e a imagem de satélite.
- **F11:** ativa ou desativa a câmera livre (`W/A/S/D` move, `Espaço` sobe, `X` desce e `Shift` acelera).
- **F12:** alterna o Anti-Aliasing (`FXAA` → `MSAA 2x` → `MSAA 4x` → `MSAA 8x` → `OFF`).
- **O:** alterna entre projeção Perspectiva e Ortográfica.
- **R:** recarrega os shaders em tempo real (*hot-reload*) e as rotas de Bézier dos patos.
- **Controles do Editor de Props (F4):** `Ctrl+S`/`F2` salva, `1`–`9` e `[`/`]` escolhem o prop, `Enter` posiciona, `Tab` alterna seleção (prop/poste/árvore), `Delete`/`Backspace` apaga, `Z` desfaz, `Q`/`E` rotaciona, `Setas`/`Numpad 2,4,6,8` move, `+`/`-` escala, `PageUp`/`PageDown` ajusta altura, `G` alterna *snap*, `F` alinha à via, `B` modo cerca e `Home` foca no selecionado.
- **Controles do Editor de Terreno (F5):** `Ctrl+S`/`F2` salva, `1`–`9` escolhe a ferramenta, `[`/`]` alterna submodo/material, `+`/`-` ajusta o raio do pincel, `Q`/`E` ajusta a força, `Z` desfaz, `T` alterna iluminação, `N` suaviza e `Enter` confirma a ação.


## Funcionalidades
* **Malhas poligonais complexas:** Ônibus, prédios, marcos, paradas, pontes, letreiros e cercas são carregados via `tiny_obj_loader`.

* **Transformações geométricas controladas pelo usuário:** posição, orientação do ônibus, bem como sua suspensão, são compostas exclusivamente com matrizes em [include/matrices.h](include/matrices.h), incluindo aceleração, freios, ré e esterçamento das rodas e volante.

* **Câmeras:** Câmera do dashboard (primeira pessoa no motorista) com painel e volante modelados, câmera do vidro (bumper cam) e câmera em terceira pessoa (orbital livre com retorno automático à traseira), bem como uma câmera livre no modo debug.

* **Instanciamento de objetos:** Árvores, postes, barreiras de concreto e props do cenário utilizam renderização instanciada.

* **Testes de intersecção e colisão:** As colisões estão em [src/collisions.cpp](src/collisions.cpp) e contam com BVH de segmentos no meio-fio (colisão com a roda) e OBB em pontes/guarda-corpos (colisão com a latarria). O sistema de paradas também conta com colisão invisível com as rodas do ônibus, para sinalizar ao sistema de paradas que o ônibus se encontra nela e parado.

* **Iluminação:** Uso de fragment shader avaliando a função Disney BRDF na luz solar e luzes locais em todos os objetos.

* **Névoa atmosférica:** a névoa é aplicada exponencialmente de acordo com a distância (`exp(-fog_density * frag_cam_dist)`)  e possui uma variável para ajuste de intensidade.

* **Vidros e espelhos:** Vidros desenhados em uma passada após objetos opacos, com shader fragment combinando o alfa da textura com o reflexo ambiente e o fator Fresnel de clearcoat para tornà-lo mais ou menos transparente dependendo do ângulo. Espelhos são feitos usando a técnica da água (reflexo planar em FBO).

* **Mapeamento de texturas:** São utilizadas texturas difusas para os objetos, enqunato o terreno utiliza a combinação de splatmap, normal maps, mapas ARM e macro albedo (texturas com essa combinação baixadas do [PolyHaven](https://polyhaven.com/)).

* **Movimentação com curva de Bézier cúbica:** Os patos nadando na represa seguem curvas de Bézier cúbicas.

* **Animações e física baseadas no tempo:** A cinemática e a suspensão massa-mola-amortecedor sobre o relevo, quebra-molas e desníveis, bem como portas, câmeras, nado dos patos, água, fumaça e ciclo solar/lunar usam deltaT.

* **Sistema de Partículas e Fumaça (funcionalidade extra):** Implementado em [src/particles.cpp](src/particles.cpp) com pool de 512 partículas e renderizadas em uma chamda instanciada com textura procedural, com rodas e escapamento produzindo-a.

* **Sistema de passageiros, paradas e navegação:** Simulação de passageiros por horário, com sistema de embarque/desembarque, botão de parada, aviso de parada e guias visuais de navegação.

### Funcionalidades além da [SPEC.md](SPEC.md)

* **Sistema de Áudio posicional e efeitos sonoros:** mixagem própria sobre o áudio da [SDL3](https://libsdl.org/) das amostras de RPM com câmbio automático virtual, partida e parada, portas, freio, ré, freio de mão e ar da suspensão e freios.

* **Água reativa com reflexo e refração:** Água realista com reflexos planares, refração, absorção Beer-Lambert, cáusticas, espuma de margem, ripples e pontos de esteira gerados pelos patos.

* **Skybox dinâmica e ciclo de tempo:** Skybox mescla 4 mapas HDR equiretangulares, além de céu noturno procedural, com Lua e órbita solar contínuos baseados na posição geográfica real.

* **Iluminação veicular:** Ônibus possui farol baixo/alto, lanternas trasieras, luzes de freio, ré, pisca(alerta) e letreiro iluminado.
* **Anti-aliasing:** Opções de MSAA (2x, 4x e 8x), FXAA (pós-processamento) e desligado.

* **Menu, splash screen e persistência de configurações:** Tela de abertura com barra de progresso, menu inicial, menu de pausa e menu de configurações funcionais com opções de qualidade gráfica e preferências. Em vídeo: modo de tela (tela cheia sem borda na resolução do monitor, tela cheia exclusiva com escolha de resolução, ou janela), janela redimensionável que lembra tamanho e posição, escala de renderização (100% a 50% da resolução da janela, ampliada com filtro bilinear) e escala da HUD automática pela escala do monitor.

* **Editores de terreno e props:** Inclusão de editores in-game e offline de terreno, ruas, relevo (F5) e um editor de props para colocação de objetos 3D com gravação em arquivo de texto instanciado pelo jogo. 

* **LOD 2D para árvores distantes:** Para melhorias de performance, árvores longe da câmera são amostradas por um atlas de textura.

## Dificuldades e ausências
* Os pedestres teriam animações realistas baseadas no tempo, bem como densidade de pedestres dependendo do local e movimentação pelas calçadas utiliziando curvas de Bézier. Entretanto, apesar de parte do código para isso estar realizado, bem como animações e modelos do [Mixamo](https://www.mixamo.com/) já baixadas localmente, o jogo, no estado atual, não conta com essa implementação.

* O posicionamento dos props no terreno e a montagem do cenário como um todo toma muito tempo e está longe do nosso desejo para a versão final do jogo.

* Tivemos uma proposta que consideramos ambiciosa, e, apesar de termos feito o código de partes importantes da disciplina sem IA (colisão, suspensão, câmera, sistema inicial de iluminação, entre outros), a complexidade de sistemas que desejávamos no jogo requeriu uso extensivo de IA.

* As sombras, apesar de já pré-planejadas e com código do sistema de iluminação e estilo artístico final já as estarem considerando, acabaram ficando de fora dessa versão do jogo a ser entregue.

* Vulkan no lugar do OpenGL era um sonho inicial mas acabou sequer sendo testado devido à complexidade do resto dos sistemas.

## Contribuição de Pedro
* Construção inicial da engine e inserção do ônibus na base do professor.
* Iluminação por hora do dia (auxílio de IA).
* Sistema de névoa.
* Câmera livre.
* Sistema inicial de iluminação (faróis e postes).
* Meio fio e postes "semi procedurais" seguindo o asfalto (auxílio de IA).
* Colisões com meio fio e AABB das rodas.
* Colisões na ponte (auxílio de IA para replicar a lógica de colisão).
* Tela inicial com logos da UFRGS/Inf (auxílio de IA).
* Melhorias QoL gerais (auxílio de IA e sozinho).
* Sistema avançado de iluminação (luzes de freio, luzes considerando a geometria dos faróis do ônibus, lens flare, raios de abertura e emissividade do letreiro).
* Tela cheia e seleção de resolução (auxílio de IA).
* Água, reflexos e animação de movimentação (ripple effect) (auxílio de IA).
* Implementação de skyboxes (auxílio de IA).
* Sistema de passagem do tempo (auxílio de IA).
* Terreno seguindo mapa de altura real.
* Editor de terreno offline (edição de PSD) (auxílio de IA).
* Editor de terreno in-game (auxílio de IA).
* Editor de props (auxílio de IA).
* Colocação de prédios, árvores e props no geral.
* Mapeamento de textura do terreno (auxílio de IA).
* Iluminação global (Disney BRDF) (auxílio de IA).
* Menu inicial e de configurações (auxílio de IA).
* MSAA e FXAA (auxílio de IA).
* Otimizações de desempenho e configurações intermediárias de distância de visão, detalhes do terreno, reflexos, etc.
* Lógica das paradas de ônibus e passageiros.
* Navegação com dicas visuais (auxílio de IA).
* Correção de bugs e crashes.
* Texturas realistas de terreno e AF, normal mapping, roughness, etc. (auxílio de IA).
* Quebra-molas.
* Documentação.

## Contribuição de Eric
* Modelo 3D e texturas do GranMidi 2005 (Branquinho)
* Câmera Orbit que segue o ônibus
* Câmera Bumper que fica fixada no parachoque do ônibus e aponta para a frente
* Câmera interna do motorista (primeira pessoa), com controle pelo mouse (auxílio de IA)
* Lógica de movimentação do ônibus: aceleração, força do motor, forças de atrito, frenagem, gravidade em aclive
* Rotação das rodas, esterçamento da roda dianteira
* Modelo de suspensão ajustável com parâmetros (auxílio de IA)
* Abrir/fechar portas do branquinho (auxílio de IA)
* Ponteiros do painel do ônibus (auxílio de IA)
* Efeitos sonoros espaciais: motor, freio, portas com acionamento pneumático (auxílio de IA)
* Assets: RU6, parada de ônibus, ponte, guarda-peito, cerca
* Assets: Prédio genérico, LAMEF, IPH, pórtico, letreiro UFRGS, patos (auxílio de IA)
* Patos na represa seguem trajetória definida por curva de Bezier
* Ajustes no heightmap e nas ruas
* Posicionamento dos assets no mapa (prédios, árvores, pontes)
* Slider de volume no menu de configurações (auxílio de IA)

# Tecnicalidades

## Estrutura do repositório

- `src/`, `include/`: código-fonte C++; shaders GLSL em `src/shaders/` (lidos em tempo de execução).
- Dependências externas (SDL3, GLM, Jolt, glslang e bibliotecas do Vulkan) são baixadas pelo CMake na configuração; ver [COMPILACAO.md](COMPILACAO.md).
- `data/`: modelos, texturas, sons e dados do terreno.
- `tools/`: scripts e ferramentas offline (terreno, postes, rotas dos patos).
- `docs/`: guias técnicos, notas e o enunciado do trabalho.
- `images/spec/`: imagens referenciadas pela `SPEC.md`.

## Compilação e execução

Com MSYS2 UCRT64 (ou MinGW-w64) e CMake:

```powershell
cmake --preset mingw
cmake --build --preset build
.\bin\RelWithDebInfo\main.exe
```

O jogo usa **Vulkan 1.3** (a versão entregue na disciplina usava OpenGL 3.3, removido depois). Para a versão de depuração, use os presets `mingw-debug` / `build-debug` (executável em `bin/Debug/`). O jogo ajusta o diretório de trabalho para a pasta do executável e carrega os shaders de `../../src/shaders` e os recursos de `../../data`, então pode ser iniciado de qualquer lugar. Mais opções de compilação em [COMPILACAO.md](COMPILACAO.md).

## Edição Manual de Terreno (`terreno_editavel.psd`)

Os arquivos `data/terrain/terreno_editavel.psd` e `*.exe` ficam no `.gitignore` por conta do tamanho do PSD. Por isso, **o jogo não executa a ferramenta de PSD automaticamente**: ele carrega diretamente os splatmaps versionados (`data/terrain/splatmap_0.png` e `data/terrain/splatmap_1.png`) e as árvores (`data/terrain/trees.txt`).

Para editar as máscaras de asfalto e materiais manualmente (Affinity Photo / editor com suporte a PSD multicamadas):

1. **Se ainda não tiver o executável ou o PSD gerado localmente**, compile a ferramenta e gere o PSD a partir dos splatmaps atuais:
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

## Editor de Cenário in-game (F4) e editor de props (F5)
Necessário estar com `debug mode` ativo nas configurações.

Veja mais em [docs/PROP_EDITOR_GUIDE.md](docs/PROP_EDITOR_GUIDE.md) e [docs/TERRAIN_TECHNICAL_REFERENCE.md](docs/TERRAIN_TECHNICAL_REFERENCE.md).

# Créditos e Licenças de Assets

* **Árvores da floresta (`plane_sum`, `beech_sum`, `oak_sum`, `locust_sum`, `walnut_sum`, `hazel_sum`, `thicket_sum`):** baseadas em *"Gravel Rally tree pack (27 trees, 3 seasons)"* ([Sketchfab](https://sketchfab.com/3d-models/gravel-rally-tree-pack-27-trees-3-seasons-65da19fc1a4449a988f8dbaf2513ae59)) por **deni_spa** ([perfil](https://sketchfab.com/deni_spa)), licenciado sob [CC-BY-4.0](http://creativecommons.org/licenses/by/4.0/).
* **Vegetação complementar (`data/trees/`):** `anthurium` (`anthurium_botany_01_1k`) e `palm_tree` (`realistic-palm-tree-4-free`).
* **Texturas do terreno e HDRIs do céu (`data/textures/`, `data/terrain/`, `data/sky/`):** texturas base (`rocky_terrain_02`, `red_brick` listadas em `data/textures/FONTES.txt`), conjuntos PBR do terreno (albedo, normal e ARM) e mapas HDRI de céu diurno, pôr do sol e crepúsculo obtidos do [Poly Haven](https://polyhaven.com/) (licença CC0).
* **Mapa estelar do céu noturno (`data/sky/starmap_nasa.hdr`):** mapa estelar da NASA (domínio público).
* **Modelo e sons do ônibus (`data/branquinho/`):** Mascarello Gran Midi 2005 (VW 17-230 EOD) adaptado de pacote comunitário do OMSI 2 para uso acadêmico, com identidade visual do circular "Branquinho" da UFRGS.
* **Pato na represa (`data/duck/`):** modelo `duck.obj` com textura `mallard-hen.jpg`.
* **Prédios e estruturas do Campus do Vale:** pórtico, RU6, IPH, LAMEF, prédio do Vale, paradas, ponte/barragem, guarda-peitos, cercas e letreiro UFRGS modelados pela dupla.
* **Bibliotecas e código-base:** template da disciplina ([cgvis-base-trabalho-final](https://github.com/cgvis-inf-ufrgs/cgvis-base-trabalho-final)), `SDL3` (janela, entrada, controles e áudio), `GLM`, `volk`, `vk-bootstrap`, `Vulkan Memory Allocator`, `glslang`, `Jolt Physics`, `tiny_obj_loader`, `stb_image` e fontes bitmap adaptadas de `freetype-gl`. A versão entregue na disciplina usava `GLFW` e `miniaudio` (MIT-0 / domínio público).
