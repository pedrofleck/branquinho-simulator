# Adaptar código base OpenGL para Vulkan

PROMPT: Adapte as funcionalidades do código base OpenGL para Vulkan, considerando as restrições impostas na especificação do trabalho.

---

# Modularização do código OpenGL

PROMPT: Separe o código de main.cpp em módulos distintos (scene, camera, bus) preservando todas as funcionalidades existentes e verifique a compilação no backend OpenGL.

---

# Limpeza e simplificação do main.cpp

PROMPT: Remova todo o código legado e não utilizado de main.cpp (modelos antigos, variáveis de torso/antebraço, ângulos de Euler e textos de debug), mantendo apenas a renderização do ônibus com textura e o plano, e verifique se a compilação continua funcionando.

---

# Sistema de iluminação solar, hora do dia e névoa

PROMPT: Crie um módulo de iluminação (lighting.h e lighting.cpp) com suporte à posição do Sol (hora do dia), cor ambiente e névoa exponencial, e atualize o fragment shader com iluminação difusa e especular (Blinn-Phong com Fresnel).

---

# Correção e integração de main.cpp

PROMPT: Resolva os marcadores de conflito de merge em main.cpp, integrando o carregamento do terreno de teste, cinemática com Delta T e os controles de iluminação e movimentação.

---

# Implementação de V-Sync e indicador no HUD

PROMPT: Implemente o controle de sincronização vertical (V-Sync) via GLFW com tecla de atalho V para alternar e atualize o HUD para exibir o status do V-Sync junto ao FPS.

---

# Adição do modelo de poste de luz com ponto de luz direcionado

PROMPT: Carregue e renderize o modelo lightpole.obj na cena com um ponto de luz posicionado no topo apontando para baixo (sem emissão de luz para cima) no sistema de iluminação e no fragment shader.

---

# Centralização dos postes no módulo de iluminação e painel de ajuste em tempo real no shader

PROMPT: Separe cor e intensidade na estrutura PointLight, mova a criação e renderização dos postes de luz para a classe Lighting e adicione constantes de ajuste em tempo real no topo de shader_fragment.glsl para recarregamento via tecla R.

---

# Implementação dos faróis frontais assimétricos do ônibus com controle pela tecla L

PROMPT: Implemente os faróis frontais do ônibus vinculados à sua matriz de modelagem e orientação, com ângulos assimétricos realistas entre os lados esquerdo e direito, dispersão periférica no shader e alternância ligada/desligada pela tecla L.

---

# Ciclo de estágios dos faróis frontais (tecla L), lampejo/luz alta (tecla P) e remoção das luzes laterais

PROMPT: Configure o ciclo da tecla L para ligar na primeira vez a luz menor do meio (_tex_electric__emissive_), na segunda vez o farol principal maior (_tex_low_beam__emissive_) e na terceira desligar; configure o farol separado de luz alta (_tex_high_beam__emissive_) para piscar com um toque na tecla P ou travar aceso ao segurar P até que P seja pressionada novamente; e remova a emissão das luzes laterais do ônibus.

---

# Geração de terreno a partir de mapa topográfico PNG 16 bits (vale.png)

PROMPT: Implemente o carregamento direto do mapa topográfico data/vale.png em PNG de 16 bits via stbi_load_16 para gerar a malha do terreno com normais analíticas suaves e consulta de altura bilinear GetTerrainHeight(x, z) para posicionar o ônibus e os postes sobre o relevo.

---

# Implementação de suspensão no ônibus

PROMPT: Temos uma implementação primitiva de uma suspensão no ônibus, mas as rodas não acompanham o terreno. Implemente um modelo de suspensão com parâmetros ajustáveis.

---

# Modificar centro da câmera look-at

PROMPT: Atualmente a câmera orbita o eixo traseiro do ônibus, que é a sua origem. Mova o centro da câmera Orbit para o meio do ônibus.

---

# Comportamento da suspensão em subida ou descida

PROMPT: A suspensão está apresentando um comportamento meio estranho quando o ônibus está subindo ou descendo um terreno inclinado.
Quando está subindo, as molas são comprimidas e o ônibus fica mais baixo que o normal. Já quando está descendo, o ônibus fica bem alto, com a suspensão esticada. Investigue e conserte este bug

---

# Material da carroceria do ônibus

PROMPT: Aplique à carroceria do ônibus um material que tenha aparência de um veículo pintado de branco.

---

# Meio-fio 3D em todo o asfalto com rebaixamento de 10 cm e topo rente ao relevo

PROMPT: Integre e finalize o meio-fio 3D ao longo de toda a borda do asfalto a partir da branch existente. Rebaixe a superfície do asfalto em 10 cm para formar um degrau vertical de 10 cm na borda da pista, mantendo o topo do meio-fio rente ao relevo do entorno.

---

# Meio-fio sobre a borda do asfalto com topo liso e nivelamento do entorno plano

PROMPT: Posicione o meio-fio 3D sobre a borda externa do asfalto, alinhando sua face externa exatamente ao limite da pista. Suavize a variação longitudinal do meio-fio e mantenha sua superfície superior plana e nivelada, ajustando também o terreno adjacente ao nível do meio-fio em trechos planos sem alterar subidas e descidas.

---

# Remoção de sobreposição em terreno baixo, corte nítido de grama e meio-fio só no asfalto escuro

PROMPT: Corrija a sobreposição de grama sobre o asfalto em pontos de terreno baixo (como na Av. Bento Gonçalves) e elimine o vazamento da transição de textura de grama para dentro do asfalto. Restrinja a geração do meio-fio 3D e do rebaixamento exclusivamente ao asfalto escuro, removendo-os do asfalto secundário de concreto, e confirme se edições nas áreas de asfalto no .psd atualizam o meio-fio automaticamente.

---

# Correção de vazamentos nas junções sem meio-fio e bordas do terreno

PROMPT: Salve a etapa atual no Git e corrija os artefatos de vazamento no terreno que surgiram em junções sem meio-fio (como nas transições entre asfalto escuro e concreto secundário).

---

# Splash screen escalável com logos INF e OpenGL

PROMPT: Implemente uma splash screen 2D em OpenGL com fundo branco e layout responsivo à resolução da janela (preservando a razão de aspecto), exibindo os logotipos do INF/UFRGS (rasterizado em alta resolução a partir do SVG em `temp/`) e do OpenGL lado a lado no centro, acompanhados abaixo pelo texto `"INF01047 - Computação Gráfica e Visualização I"`.

---

# Carregamento assíncrono em background com duas splash screens

PROMPT: Refatore o carregamento inicial da cena para execução assíncrona em duas fases (decodificação de texturas, heightmap, meio-fio e malhas `.obj` em thread secundária, seguida de upload fatiado por frame para a GPU na thread principal sem race conditions). Exiba inicialmente a splash screen institucional sem barra de progresso por 3 segundos enquanto os recursos carregam em segundo plano e, em seguida, faça a transição para uma segunda splash screen com barra de carregamento centralizada na parte inferior animada por $\Delta t$.

# Freio e gravidade do ônibus

PROMPT: Implemente aceleração, freio e a força da gravidade (quando o ônibus está num terreno inclinado). A aceleração (tecla W) já está implementada. Faça com que a força do freio comece devagar e aumente até um certo limite quando a tecla S é apertada, e caia pra zero (mais rapidamente) quando S é solta. Faça com que S aplique apenas a força do freio. Depois que o ônibus para completamente, com a tecla S ainda sendo pressionada, o freio continua aplicado, ou seja o ônibus não se movimenta nem para frente nem para trás. Quando a tecla S é solta e depois pressionada novamente, aí a marcha a ré é engatada e o ônibus se movimenta para trás, e então a tecla W passa a funcionar como freio.


---

# Curva de potência do motor (marcha reduzida automática)

PROMPT: Agora o ônibus está muito lento para subir terrenos ingremes, tem como simular uma marcha mais reduzida na força de aceleração do ônibus? Talvez usando a velocidade do próprio ônibus para simular, quanto mais devagar o ônibus, mais força ele tem, e conforme acelera a força cai e fica como está agora, por exemplo. Ou existe algum outro jeito melhor?

---

# Inicialização em tela cheia e alternância com Alt+Enter

PROMPT: Configure a janela GLFW em main.cpp para iniciar em tela cheia no monitor primário preservando o tamanho e a posição anteriores da janela para alternância em tempo real com Alt+Enter.

---

# Normalização geométrica do asfalto, cruzamentos e filtragem de árvores

PROMPT: Crie um script offline para retificar e uniformizar a largura do asfalto principal em splatmap_0.png (substituindo bordas onduladas por retas e curvas suaves sem fechar canteiros centrais ou gerar entalhes em cruzamentos T, arredondando os cantos das interseções e mantendo compatibilidade com o meio-fio em scene.cpp), e filtre trees.txt para remover árvores sobre a pista ou meio-fio.

---

# Posicionamento de postes ao longo do asfalto, iluminação dinâmica e IDs visuais

PROMPT: Gere os postes de iluminação ao longo do asfalto principal (em um lado nas vias simples e nas bordas externas de ambos os sentidos em vias duplas com canteiro central), implemente a seleção dinâmica das luzes mais próximas com alcance ampliado no shader e exiba IDs flutuantes acima dos postes (alternáveis por atalho) para facilitar a remoção ou ajuste individual.
---

# Texturas do ônibus por material (map_Kd do .mtl)

PROMPT: Aplique as texturas no ônibus conforme foi mapeado no Blender.

---

# Tabela de materiais do ônibus definida em código

PROMPT: Existem outros objetos no ônibus que tem mais de um material, como as rodas e as portas. Implemente uma tabela de materiais que será utilizada para aplicar os materiais corretos às diferentes partes do ônibus. Note que nós queremos definir os parâmetros do material em código, e não usar os que foram gerados pelo .mtl.


---

# Câmera Orbit controlada pelo mouse com retorno automático à traseira

PROMPT: Faça com que a câmera Oribt (que é a default) use o mouse para girar, sem precisar clicar com o botão do mouse, e esconda o cursor da tela. A câmera Bumper permanece do jeito que está. Quando a câmera Orbit é movida, ela fica parada no máximo 3 segundos na posição que o jogador deixou, depois ela suavemente retorna para a traseira do ônibus e acompanhe sua rotação.
---

# Troca automática de marcha ao segurar o freio

PROMPT: Mude o comportamento do freio. Com o ônibus em movimento para frente, quando o jogador segura a tecla S, o ônibus freia até parar. Depois de parado, ainda segurando a tecla S, ele automaticamente engata a marcha ré e anda para trás, sem que seja necessário soltar o S e pressionar novamente. O inverso também vale, com o ônibus andando para trás e segurando W, primeiro o freio aciona, depois o motor acelera o ônibus para frente.

---

# Freio de mão na tecla Espaço

PROMPT: Adicione um freio de mão na tecla Espaço

---

# Restaurar câmera livre

PROMPT: A câmera livre não está se movendo quando clico o mouse, ela devia continuar como era antes, com o cursor aparecendo e girando quando o jogador clica com o mouse e arrasta.

---

# Som do motor do Branquinho

PROMPT: Foram adicionados vários arquivos de som na pasta data/branquinho/sound, use eles para implementar som no Branquinho.

---

# Troca do modelo do Branquinho pelo v2

PROMPT: Eu encontrei um modelo novo para o Branquinho, troque o atual por ele. O modelo está na pasta data/branquinho_v2, as texturas já estão na pasta Texture.


---

# Nivelamento do asfalto da represa ao tabuleiro da ponte

PROMPT: Eleve o trecho reto do asfalto ao lado da represa em `data/vale_processed.png` para nivelá-lo à pista da ponte (`Ponte #11`), aplicando transições longitudinais suaves para o terreno existente nas duas extremidades e taludes laterais sem alterar a elevação da água da lagoa, e compense o `y_offset` da ponte em `data/terrain/props.txt` para preservar sua altitude global.

---

# Colisão das pontes (tabuleiro com as rodas e guarda-peitos com a lataria)

PROMPT: Implemente em `collisions.h` e `collisions.cpp` a colisão para todas as instâncias de ponte (`barragem.obj`): a superfície do tabuleiro deve colidir com as rodas do ônibus (integrada à consulta de altura da suspensão) e os guarda-peitos laterais devem colidir com a lataria do ônibus via OBB vs OBB (SAT) com verificação de sobreposição vertical.

---

# Substituição do logo OpenGL pelo logo da UFRGS na splash screen

PROMPT: Substitua o logotipo do OpenGL na splash screen inicial pelo logotipo da UFRGS rasterizado a partir de `Logo_UFRGS_formato_SVG-01.svg`.

---

# Colisão com a zona de parada (`zona_parada`) para detecção das 4 rodas

PROMPT: Implemente a colisão nos props no piso em frente às paradas de ônibus, no caso, não afeta nada no ônibus, mas quando as 4 rodas estiverem em cima, guardamos uma flag dizendo que o ônibus está na parada

---

# Sistema de renderização de água estilo Star Fox Adventures (paleta escura e atmosférica)

PROMPT: Quero implementar um sistema de renderização de água em OpenGL 3.3 (GLSL `#version 330 core`) inspirado na água de *Star Fox Adventures* (GameCube), porém com uma paleta **mais escura, profunda e atmosférica**.

Proponha um plano conciso de integração respeitando os padrões, abstrações e estilo de código já existentes no repositório, e só então implemente.

### 1. Requisitos visuais e técnicos da água
A água deve reproduzir o aspecto denso, "molhado", refrativo e reativo de *Star Fox Adventures*, adaptado para um tom mais escuro:

1. **Refração real da cena submersa (obrigatório):**
   - Capturar a cena opaca (cor e profundidade) em um FBO antes de desenhar a água (ou reutilizar o buffer de cena existente).
   - No fragment shader da água, amostrar a textura de cor em screen-space aplicando distorção de UV baseada em duas camadas de normal map (ou DuDv/ruído procedural se não houver assets de textura) deslizando em direções e velocidades diferentes.
   - Evitar artefatos de vazamento de objetos fora d'água na refração (checando profundidade ou zerando o offset quando o pixel amostrado estiver acima da superfície da água).

2. **Escurecimento físico por profundidade (Beer-Lambert):**
   - Calcular a profundidade real da água por pixel reconstruindo a profundidade linear da cena e da superfície da água via depth buffer.
   - Aplicar absorção de cor exponencial (`exp(-depth * extinction)`): raso com transparência e refração visíveis (tom azul-petróleo/esverdeado escuro), transitando rapidamente para uma cor profunda bem escura (azul-abissal / quase preto).
   - Aplicar *soft edges* (alpha suave quando `depth` tende a 0) para eliminar o corte seco entre a água e o terreno.

3. **Reflexos com Fresnel:**
   - Avalie o custo/complexidade no motor atual e escolha a melhor abordagem entre:
     - **Opção A (preferencial para planos de água em altura constante):** Reflexo planar em um FBO de resolução reduzida (ex.: 50%), invertendo a câmera no plano da água e usando `glEnable(GL_CLIP_DISTANCE0)` (`gl_ClipDistance[0]`) nos shaders opacos.
     - **Opção B (se houver múltiplos planos em alturas variadas ou restrição de performance):** Reflexo baseado no skybox/cubemap ou cor ambiente do céu + gradiente de horizonte.
   - Misturar refração e reflexo usando aproximação de **Fresnel (Schlick)** baseada na normal perturbada, garantindo que ângulos rasantes reflitam bastante e olhando de cima predomine o fundo escuro refratado.
   - Adicionar **brilho especular nítido** da luz principal para reforçar o contraste de superfície úmida sobre a água escura.

4. **Cáusticas sutis e espuma de borda:**
   - Projetar cáusticas animadas (procedurais ou por textura) visíveis apenas em águas rasas, desvanecendo com a profundidade.
   - Adicionar uma linha discreta e orgânica de espuma/brilho de contato onde `waterDepth` for muito pequeno (modulada por ruído para não parecer uma faixa artificial).

5. **Movimento e interatividade:**
   - Adicionar deslocamento suave de vértices (ondas de baixa amplitude) se a malha da água for subdividida (ou gerar um plano subdividido configurável).
   - Expor uma API simples para **ripples reativos** (ex.: ring buffer de até 16 ondas passadas via uniforms `vec4(x, z, startTime, strength)`) que perturbam a normal em anéis expansivos quando objetos/personagens tocam a água.

### 2. Restrições de implementação (OpenGL 3.3)
- Compatível estritamente com **OpenGL 3.3 Core Profile** e **GLSL 330 core** (sem extensões modernas de OpenGL 4.x ou compute shaders).
- Se o projeto não tiver texturas prontas de normal/DuDv/ruído, gerar texturas procedurais tileáveis na inicialização (ou implementar ruído eficiente no shader) para que o efeito funcione imediatamente sem depender de assets externos.
- Centralizar todos os parâmetros visuais em uma struct/configuração fácil de ajustar (cores rasa/profunda, coeficiente de absorção, força da distorção, velocidade das ondas, intensidade do Fresnel, brilho especular, intensidade de espuma e cáusticas).
- Garantir limpeza adequada de recursos OpenGL (FBOs, texturas, VAOs/VBOs, shaders) e suporte a redimensionamento da janela/viewport (resize dos FBOs).

### 3. Entrega esperada
- Implementação completa e compilável integrada ao loop de renderização.
- Breve explicação de onde ajustar os parâmetros de cor/escurecimento e como disparar os ripples reativos a partir da lógica do jogo.

Esse prompt acima foi gerado por uma IA que não teve acesso ao código. Considere que temos apenas textura atualmente para água, faça de forma que não faça diferença a profundidade (ou seja falsa, com textura, ou o fundo não seja visível), visto que não entraremos dentro da água

---

# Editor 2D e 3D extensível de props (catálogo, ponte, postes e árvores)

PROMPT: Implemente um sistema extensível de edição de props em 2D e 3D (com arquitetura modular semelhante a um editor de engine, permitindo cadastrar novos objetos via catálogo) e documente o fluxo de uso em um guia Markdown (`PROP_EDITOR_GUIDE.md`). Configure a ativação do editor 3D na tecla `F4` e o hot-reload de instâncias na tecla `F3`. Adicione suporte ao prop `ponte` com alinhamento padrão pelo centro/interior do asfalto, corrija a movimentação pelas setas direcionais e permita a seleção unificada de qualquer prop, poste de iluminação (`lightpoles.txt`) ou árvore (`trees.txt`) diretamente no editor 3D.

---

# Sistema de hora do dia, persistência temporal e ciclo sutil de névoa

PROMPT: Implemente um sistema de hora do dia integrado à iluminação solar e atmosférica existente, com alternância entre os modos Normal (5 minutos reais = 1 hora simulada), Hora Atual do sistema e Controle Livre (`J`/`K`), armazenando o tempo simulado e a contagem de dias para uso por outros sistemas. Configure o início padrão da simulação às `06:45`, com névoa matinal sutilmente mais densa no começo da manhã e dissipação gradual durante a noite, sem exageros visuais.

---

# Sistema dinâmico de passageiros nas paradas e no ônibus

PROMPT: Implemente um sistema numérico de geração, embarque e desembarque de passageiros nas paradas e no ônibus, variando dinamicamente conforme o horário do dia, o perfil de fluxo de cada parada (`#19` alto, `#21` alto, `#23` baixo, `#24` muito baixo, `#26` baixo, `#27` alto, `#28` médio, `#29` médio, `#32` médio, `#33` médio; futuras Aplicação e IPH dentro com fluxo médio) e uma variância aleatória. Considere os picos horários de subida e descida (`06:30–08:00` subida concentrada no Pórtico e descida distribuída; `08:00–10:00` com maior subida nas demais paradas; `10:00–10:30` e `11:30–12:00` médio distribuído; `12:00–13:00` alto com picos entre Pórtico, RU6 e `#28`; `13:00–13:30` alto distribuído; `15:00–15:30` médio distribuído; `17:00–17:30` alto com mais descidas no Pórtico e `#29`; `18:00–19:00` médio com pico de subida no RU6 e descida no Pórtico e `#29`; `18:30` em diante zero no IPH; `19:00–22:30` baixo; `22:30–06:30` zero em todas as paradas). Utilize inicialmente intervalos de `3–5 s` (média `4 s`) para cada embarque/desembarque simultâneo, iniciando `3–5 s` após o ônibus parar completamente dentro da `zona_parada`.

---

# Ajustes de fluxo de passageiros, rota circular, botão de parada e spawn inicial

PROMPT: Reduza em 1/3 a quantidade média de passageiros nas paradas, reduza em 1 segundo o tempo médio de embarque e desembarque e em 2 segundos o atraso inicial antes do início do embarque/desembarque. Readicione a parada `#129` (e sua respectiva `zona_parada #128`) com perfil de fluxo baixo (`FLOW_LOW`). Impeça o surgimento de novos passageiros na parada atual enquanto o ônibus permanecer nela e até que pare em outra parada. Reduza a distância de visibilidade dos ícones das paradas. Implemente o botão vermelho indicador de parada solicitada, acendendo entre `1` e `4` segundos (média `2 s`) após sair da parada anterior sempre que algum passageiro a bordo desejar descer na próxima parada da rota circular (`27 -> Aplicação -> 26 -> 24 -> 23 -> 21 -> 129 -> 19 -> 33 -> 32 -> 29 -> IPH 2 -> 28 -> 27`, ignorando as futuras até serem adicionadas). Reposicione o spawn inicial do ônibus para iniciar paralelo ao meio-fio um pouco antes da parada `#27`.

---

# Aviso de parada perdida, resiliência de rota e marcadores 3D estilo GTA PS2

PROMPT: Adicione um aviso centralizado na tela (`PARADA PERDIDA!`) em texto branco com contorno preto abaixo dos botões do ônibus, visível por `3` segundos ao perder uma parada com demanda. Torne o rastreamento da rota e o botão vermelho resilientes para casos em que uma parada seja pulada e o ônibus pare diretamente em uma parada seguinte. Implemente uma flecha 3D verde semitransparente na tela (alternável pela tecla `/`) inspirada nos marcadores de GTA de PS2, apontando em linha reta para a próxima parada da rota sem considerar a malha viária. Adicione também no centro da próxima parada um marcador luminoso cilíndrico com feixes verticais no estilo GTA de PS2, com diâmetro igual a `2/3` da menor largura do retângulo da `zona_parada`.

---

# Partida manual, faróis vinculados ao motor, IDs via F9, iluminação dos postes e refino dos marcadores

PROMPT: Altere o ônibus para iniciar com o motor desligado (exigindo partida manual pela tecla `E`) e vincule a luz menor do meio ao estado ligado do veículo sem permitir desligá-la enquanto o motor estiver ativo, fazendo a tecla `L` alternar apenas o farol principal. Oculte os números identificadores (`#ID`) dos postes e props na inicialização, exibindo-os somente após pressionar `F9`. Faça os postes de iluminação acenderem automaticamente ao anoitecer e permanecerem acesos durante a noite e em meia-luz até o amanhecer. Corrija falsos positivos na detecção de parada perdida e no direcionamento da flecha ao realizar retornos próximos a uma parada. Reduza em 1 segundo o tempo médio de embarque/desembarque e aumente em 2 segundos o tempo mínimo e médio para acionamento do botão vermelho após sair da parada. Ajuste o cilindro luminoso da parada para ficar menos brilhante, mais transparente e corretamente ancorado no nível do solo; reduza o tamanho da flecha 3D verde e substitua-a durante o serviço na parada por ícones 3D indicadores de subida (azul), descida (vermelho) ou ambos simultaneamente, retornando à flecha verde assim que embarque e desembarque terminarem.

---

# Luzes traseiras, piscas (1/2/3) e freio de mão com trava (Espaço)

PROMPT: Implemente as luzes traseiras do ônibus com lanterna vermelha mais fraca quando a iluminação está ligada, luz de freio vermelha mais forte ao frear e luz de ré branca ativada ao iniciar o movimento em marcha à ré. Adicione o sistema de setas/piscas dianteiro e traseiro acionado pela tecla `1` (lado esquerdo) e `3` (lado direito), com desligamento automático ao concluir a curva ou ao pressionar novamente a respectiva tecla, além do pisca-alerta na tecla `2` (desligado apenas ao pressionar `2` novamente). Altere o freio de mão na tecla `Espaço` para funcionar como trava alternável que permanece engatada até pressionar `Espaço` novamente ou acelerar o veículo, impedindo qualquer movimento ou descida de ré em rampas enquanto estiver ativado.

---

# Iluminação do entorno pelas luzes de freio e piscas

PROMPT: Faça com que a luz de freio (vermelha) e os piscas/pisca-alerta (âmbar) iluminem os objetos do cenário ao redor do ônibus de forma semelhante aos faróis, porém com cone amplo e intensidade inferior à dos faróis frontais.

---

# Preservação da textura das lentes, ajuste cromático e redução de intensidade

PROMPT: Faça com que todas as luzes do ônibus preservem de forma transparente a textura original das lentes por baixo da emissão luminosa, ajustando os tons de laranja e vermelho para cores mais puras e saturadas em espaço linear. Reduza a intensidade de iluminação no cenário para o pisca (pouco), lanterna traseira acesa (pouco), luz de freio (médio) e luz de ré (muito). Vincule o acionamento das lanternas traseiras (sem freio) exclusivamente à tecla `L`, acendendo-as apenas junto com os faróis principais.

---

# Emissividade fraca no letreiro do ônibus enquanto ligado

PROMPT: Adicione uma emissividade fraca sobre a textura do letreiro frontal do ônibus (`Letreiros\M_Matrix_Z` e `Letreiros\M_Matrix_L`), mantendo-o sempre aceso de forma sutil enquanto o veículo estiver ligado.

---

# Reforço do letreiro e efeito óptico de luz na câmera (flare e ofuscamento)

PROMPT: Aumente um pouco a emissividade do letreiro do ônibus e implemente um efeito óptico de câmera (corona, starburst, reflexo de lente e ofuscamento sutil) sempre que a câmera passar em frente a luzes ativas (faróis, luz alta, freio, ré, piscas e postes acesos).

---

# Refinamento do letreiro, remoção de emissão do prefixo LCV 42 e ajuste do lens flare

PROMPT: Aumente um pouco mais a emissividade do letreiro (`Letreiros\M_Matrix_Z`) e remova a emissão do adesivo de prefixo `LCV 42` (`Letreiros\M_Matrix_L`) para que permaneça escuro à noite. Reduza os raios de abertura e a intensidade geral do efeito de lens flare e ofuscamento na câmera, e alinhe a origem da iluminação e do flare das luzes de freio, ré e piscas exatamente ao centro geométrico de suas lentes 3D.

---

# Integração das paradas novas do Colégio Aplicação (#776) e IPH dentro (#780)

PROMPT: Integre à rota circular e ao sistema de passageiros as novas paradas adicionadas em `data/terrain/props.txt`: Colégio Aplicação (`#776`, penúltima) e IPH dentro (`#780`, última), respeitando a ordem da rota (`27 -> 776 -> 26 -> 24 -> 23 -> 21 -> 129 -> 19 -> 33 -> 32 -> 29 -> 780 -> 28 -> 27`) e atribuindo fluxo médio (`FLOW_MEDIUM`) a ambas, com bloqueio de passageiros no IPH dentro a partir das 18:30 (`is_iph = true`).

---

# Sistema de partículas de fumaça dos pneus e escapamento (Option A + C)

PROMPT: Implemente um sistema de partículas de fumaça para as rodas e escapamento do ônibus respeitando as restrições da disciplina (`matrices.h` para álgebra linear, atualização por $\Delta t$ e OpenGL 3.3 Core). Utilize billboards instanciados com textura procedural fBm com *domain-warping*, normal esférica reconstruída no fragment shader para receber iluminação do Sol e das `point_lights[]` (com *soft-fade* de contato com o solo e hook para futuro Shadow Mapping). Acione a fumaça dos pneus em *burnout* (acelerando enquanto segura `Espaço` no freio de mão), frenagem com freio de mão, frenagem brusca no pedal, arrancada/aclive forte e curvas em alta velocidade, além de emissão sutil no escapamento traseiro esquerdo sob o para-choque (chassi VW 17-230 EOD) com o motor ligado. Ajuste a densidade, cor cinza translúcida e relevo da fumaça para aparência orgânica e impeça que as partículas atravessem o interior da carroceria (por deflexão física e *soft-fade* no shader).

---

# Retrovisores externos com câmera traseira fixa renderizada em FBO (opção B)

PROMPT: Implemente os retrovisores externos do ônibus com reflexo usando uma câmera virtual fixa ao veículo em cada espelho (`reflexion0.bmp` esquerdo e `reflexion1.bmp` direito), renderizando a cena em um FBO de baixa resolução exibido no vidro com UV espelhado horizontalmente, FOV maior no espelho direito para simular espelho convexo, culling reduzido e atualização alternada por quadro, respeitando as restrições da disciplina (`matrices.h` e OpenGL 3.3). Garanta funcionamento em qualquer câmera quando o espelho estiver visível e atualize `CHECKLIST.md`, `AGENTS.md` e `PROMPTS.md`.

---

# Portas do ônibus abrindo no embarque (dianteira) e desembarque (traseira)

PROMPT: Implemente a porta da frente do branquinho abrindo quando tiverem passageiros embarcando e a traseira quando tiverem passageiros desembarcando.

---

# Efeitos sonoros: portas, freio, ré, freio de mão e balão de ar

PROMPT: Novos sons foram adicionados, implemente eles:
- Portas abrindo e fechando (pt1_abre.wav e derivados)
- Enquanto o jogador está freando, toque freando.wav em loop
- Quando o jogador solta o freio (solta a tecla S), toque freiosolta.wav uma vez. Faça com que se o jogador apertar brevemente o S, o freiosolta.wav toca mais curto e mais baixo. Somente quando o jogador segura a tecla S por mais de 2 segundos ele toca por completo no volume normal.
- Quando a marcha ré está engatada, toque reverse.wav em loop
- Quando o freio de mão é engatado, toca freiodemao_on.wav uma vez. Quando o freio de mão é solto, toca freiodemao_off.wav uma vez.
- De tempos em tempos (tipo de 1~4 minutos), quando o ônibus tiver parado, toque balao.wav uma vez.

---

# Pivô das portas no eixo modelado de cada folha

PROMPT: O pivô das portas está no lugar errado. Atualmente está na ponta da AABB de cada folha (eu acho). Na verdade elas devem pivotar em torno do eixo que está modelado nelas. Olhando os objetos das portas no Blender, as coordenadas deles são: Porta1 (1.0658, 4.68303, 2.6355), Porta2 (1.0658, 3.86691, 2.6355), Porta3 (1.00288, 0.239205, 2.63025), Porta4 (1.00288, -0.576911, 2.63025). Não sei se essas coordenadas se mantêm as mesmas depois de exportar o .obj.


---

# Build multithreaded mantendo MinGW Makefiles

PROMPT: Mude isso para a build continuar da mesma forma que antes, mas multithreaded, de forma que não quebre para outras pessoas fazendo a build, além disso, tem que funcionar apertando o play no VSCode


---

# Menu inicial, menu em jogo com blur, configuracoes e modo debug

PROMPT: Vamos implementar um menu em jogo e inicial! O fundo do inicial, por hora, será a imagem placeholder, já o menu de em jogo será sobreposto ao jogo, que terá um leve blur por baixo. Faça um menu simples, mas bonito. Em ambos terá "Jogar (ou continuar, qunado in-game), configurações e "Voltar para a Área de Trabalho". Dentro das configurações, terá como escolher resolução (somente placeholder, ainda não funcional), reflexos (ativados ou desativados), sombras (placeholder, com alto, baixo e desligado, sendo desligado o atual), anti-aliasing (desligado, FXAA - padrão, MSAA 2, 4 e 8x) e ativar o modo debug (com esse ativo, vão funcionar as teclas F de câmera livre, editores de props e terreno, mostrar nome dos props e tudo que for relacionado a debug). Pode incluir algo que eu possa ter esquecido também


---

# Refinamento visual do menu, distancia de visao unificada, debug padrao e loading continuo

PROMPT: O menu tá "muito IA", deixe-o um pouco mais simples e bonito
A distância de árvores não é só de árvores, né? Inclui postes e prédios, se não incluir, inclua. E não tá aparecendo a opção "todas" também. O modo debug, por hora, tem que estar ativado por padrão. Demorou, também, para aprecer o menu inicial, faça a tela de carregamento ficar até o menu estar completamente carregado


---

# Resolucao funcional, escala Hi-DPI da HUD e persistencia em settings.cfg

PROMPT: Como podemos implementar resolução? E quero também ativar um modo Hi-DPI para dobrar o tamanho dos elementos da HUD em 1.5x ou 2.0x (sendo 1.0x o padrão). E quero que ele detecte a resolução do desktop para ser o padrão inicial e que as configurações sejam salvas localmente (Documentos/Branquinho) num .cfg


---

# Dropdown de resolucao por aspect ratio, limpeza das configuracoes e splash inicial de 5s

PROMPT: Faça a resolução ser um dropdown menu e seguir somente o aspecto da tela (16x10, 4x3, 16x9, etc.). Tire o texto dizendo que sombras são placeholder e o aviso que as configurações foram salvas. Aumente o tempo que a tela com o logo do Inf e UFRGS aparece em 2 segundos mas já carregando o jogo de fundo na outra thread


---

# Otimizacoes de CPU, GPU e build RelWithDebInfo

PROMPT: Existem otimizações de perfomance que poderiam ser feitas sem mudar o visual do jogo ou dificultar implementações de funções novas? -> Faça a otimização do ganho imediato e as duas de GPU


---

# Documentacao de otimizacoes futuras de CPU

PROMPT: Faça um CPU_OPTIMIZATIONS_TODO.md com essas 3 ideias e mais detalhes de implementação para fazermos caso seja necessário futuramente, mas, por hora, o uso de CPU parece baixo o suficiente, GPU que era o maior gargalo


---

# Otimizacoes de CPU, GPU e build RelWithDebInfo

PROMPT: Existem otimizações de perfomance que poderiam ser feitas sem mudar o visual do jogo ou dificultar implementações de funções novas? -> Faça a otimização do ganho imediato e as duas de GPU


---

# Documentacao de otimizacoes futuras de CPU

PROMPT: Faça um CPU_OPTIMIZATIONS_TODO.md com essas 3 ideias e mais detalhes de implementação para fazermos caso seja necessário futuramente, mas, por hora, o uso de CPU parece baixo o suficiente, GPU que era o maior gargalo


---

# Terreno em chunks com frustum culling e LOD

PROMPT: Implemente o 1 (Terreno em Chunks + Frustum Culling + LOD por Index Buffer)


---

# Reflexos em 3 niveis (Desativados, Medio a 30 FPS sem interior, Alto)

PROMPT: Implemente o 2 e 3 como opção (reflexo médio, sendo o atual alto, aí o médio fica como padrão), mas creio que faça o espelho renderizar a 30 FPS, não 2 ou 3, que creio que ficaria muito choppy. Ou estou errado?


---

# Disney Principled BRDF, trajetoria solar do Campus do Vale, noite mais escura, Sol no ceu, God Rays e Lens Flare

PROMPT: Ok, vamos para implementação do Disney BRDF, pode ser o que tu sugeriu de opção A, sobre a exposição, pode deixar a noite mais escura do que tá atualmente, mas o dia em si tá bom. Implemente, também, um sol real emissor de luz que cause lens flare e god rays quando a câmera aponta. Faça o seguir a realidade do horário e da posição geográfica do campus do Vale


---

# Correção do Clearcoat GTR1 no Disney BRDF e Pintura Fosca do Ônibus

PROMPT: O ônibus está quase completamente preto, lembre que o material dele apesar de metálico ainda é pintado por cima, então ele é meio fosco. Parece que tem algo de negativo acontecendo, porque na lataria quando freio, à noite, fica azul ao invés de vermelho nele. O que foi mudado no terreno em si na iluminação? O que posso perceber de diferente?


---

# Skybox Equiretangular HDR Dinâmico (Ciclo 24h + Mapa Estelar NASA)

PROMPT: Como podemos implementar skybox do céu? Considerando as variações de horário. Onde consigo baixar sky boxes realistas que seja livres para uso?

PROMPT: Ok, baixei os .exr do Poly Haven e o mapa noturno da NASA que tu mandou, como fazemos agora para a opção 1?

PROMPT: Feito!


---

# Correção do Encoding RLE dos HDRs do Skybox para stb_image

PROMPT: Ficou bem estranho, parece que tá muito grande as nuvens, muito próximas do mapa, e também está toda listrada em preto, como se fosse scanlines de uma TV de tubo


---

# Céu Noturno Procedural de Alta Definição no Skybox

PROMPT: Ficou incrível, só achei o céu noturno baixa resolução. Talvez dê para implementar o outro método para o céu noturno que tu tinha sugerido? Faça para testarmos, se ficar ruim, baixo da NASA em resolução maior. Tem mais um detalhe também, logo que carregou o jogo, o FPS estava muito baixo, mas logo melhorou. O que pode ser?


---

# Estrelas Urbanas Sutis e Pré-Aquecimento da GPU Antes do Menu

PROMPT: Céu está estrelado demais, faça bem mais sutil e pequenas as estrelas, ainda é uma área urbana
Pré carregue isso que faz o FPS ficar baixo antes mesmo do menu inicial do jogo para que ao iniciar o jogo já esteja no FPS normal


---

# Ajuste do Ângulo Padrão da Câmera Orbit

PROMPT: Pode baixar um pouco a altura do ângulo da câmera que segue o ônibus?


---

# Otimizações de GPU e Impostor 2D por Espécie para Árvores Distantes

PROMPT: Procure melhorias que possam aumentar o desempenho de GPU, ultimamente foi reduzido fortemente o desempenho, caso encontre coisas que mudem nada ou pouco a qualidade gráfica, já as aplique e me diga o que foi feito e o que preciso testar, caso afetem algo, me liste tudo o que pode ser feito para considerarmos opções gráficas para isso. Faça também um LOD para árvores distante fazendo uma textura 2D dela para quando estiverem longe, considere que elas podem ter tamanhos diferentes no mesmo modelo e não podem trocar de tamanho, atualmente o LOD usa árvores genéricas que estão muito feias e talvez usem mais recursos que uma textura 2D.


---

# Crossfade Bayer no LOD das Árvores, Qualidade da Água e Instancing de Props

PROMPT: Faça o pop-in do LOD ser mais sutil e faça uma versão com qualidade da água alta (atual) ou média (reduzindo o reflexo para 33% e atualizando a 30 FPS) e baixo (CaptureSceneRefraction desligado). Se conseguir fazer instancing dos props repetidos sem afetar qualidade gráfica, faça também sem ter uma configuração para isso

---

# Slider de volume 

PROMPT: Adicione um slider de volume no menu de configurações do jogo, substituindo a opção que diz "Audio Ligado/Desligado"

---

# Câmera do Motorista (Driver)

PROMPT: Adicione mais uma câmera, na posição do motorista, no interior do ônibus. Faça com que o jogador possa olhar em volta com o mouse. A tecla C alterna entre as câmeras orbit, bumper e driver.

---

# Volante Girando com as Rodas

PROMPT: Faça o volante girar junto com as rodas da frente quando o jogador pressiona A ou D.

---

# Ponteiros de Velocidade e RPM no Painel

PROMPT: Faça o ponteiro da velocidade (17.230\VW_VELOC) e do RPM (17.230\VW_RPM) funcionarem. Eles têm um vértice que faz parte de várias faces, e dele sai mais um vértice na direção do painel. Essa aresta é o pivô do ponteiro, o ponto onde ele deve rotacionar.

---

# Zoom na Câmera do Motorista

PROMPT: Faça com que seja possível dar zoom na câmera do motorista, do mesmo modo que é possível na câmera orbit.

---

# Zoom da câmera do motorista

PROMPT: Faça com que seja possível dar zoom na câmera do motorista, alterando o FOV da câmera e usando o mesmo comando de scroll da câmera Oribt

---

# Posicionamento dos Efeitos Sonoros no Ônibus

PROMPT: Façam com que os efeitos sonoros saiam do lugar certo no ônibus:
- o som do motor fica mais na parte da frente do ônibus, ao lado do motorista.
- o som das portas sai do topo de cada folha das portas
- o som dos freios e do balão podem sair um pouco mais à frente do meio do ônibus
- o apito de ré sai da traseira do ônibus

---

# Patos na Represa com Rotas de Bézier

PROMPT: Adicionei na pasta data/duck/ um modelo de um pato. Implemente patos no jogo que ficam andando em rotas pré-definidas na superfície da água da represa. A trajetória dos patos deve ser obrigatoriamente definida por curvas de Bezier. A água já possui lógica de ondas quando um objeto interage com ela (por exemplo o próprio ônibus), certifique-se de que essa funcionalidade funciona em conjunto com os patos.

---

# Reestruturação do Repositório

PROMPT: Atualmente a estrutura do repositório está bem bagunçada. Primeiro, crie uma branch nova para salvar o estado atual do projeto. Quero guardar a pasta cgvis-base-vulkan, que é a base convertida para Vulkan a partir do cgvis-base-trabalho-final. Ela não foi desenvolvido, mas podemos usar futuramente. Por enquanto essa branch ficará presa no commit atual, todos os novos desenvolvimentos, inclusive as próximas tarefas que vou escrever em seguida, serão feitos na branch main.
Em seguida, quero que vc remova o submodule cgvis-base-trabalho-final, pois ele não é mais necessário. Salve apenas uma referência dele no README.md, dizendo que o projeto foi baseado nesse template.
Depois, remova o cgvis-base-vulkan, e reestruture o projeto movendo os condeúdos de cgvis-base-opengl para a pasta raíz do repositório. MUITA ATENÇÂO nessa parte: vários trechos do código referenciam arquivos que estão em outras pastas usando caminho relativo, verifique o código inteiro buscando essas referências e ajuste para que tudo continue funcionanco como está. Também tome cuidado com o CMake.
Confira se os arquivos da pasta cgvis-base-opengl/data não estão sendo utilizados mais. e remova-os se for possível, já que restará apenas a pasta data/ da raíz do repositório.
Na raíz do projeto, mova os arquivos markdown e as imagens para dentro de uma pasta docs/, deixe na raíz apenas o README.md, SPEC.md, PROMPTS.md, CHECKLIST.md e agents.md.

PROMPT: A água está reagindo demais com os patos, ela deveria deixar um traçado sutil atrás do nado deles, não ser como se eles fossem uma pedra caindo na água. Além disso, o ônibus está reagindo com a água de cima da ponte, remova isso.

---

# Roadmap Vulkan: Fase 0 (C++20, dependências via CMake, GLM)

PROMPT: Leia o ROADMAP_VULKAN.md. Você vai dar início à implementação, começando pela fase zero. Me diga brevemente o que vc vai alterar e em quais arquivos antes de começar. Não faça commit.

---

# Roadmap Vulkan: Fase 1 (UBO de iluminação compartilhado)

PROMPT: Pode continuar com a implementação da fase 1

---

# Roadmap Vulkan: Fase 2 (shaders para SPIR-V)

PROMPT: Continue com a fase 2

---

# Roadmap Vulkan: Fase 3 (backend Vulkan 1.3)

PROMPT: Ok, o SDK está instalado, continue para a fase 3

PROMPT: No editor F5, o círculo/pincel que pinta as ruas não está posicionado corretamente. Ele segue o cursor mas está com um offset, parece que está mais para baixo e para a direita do cursor real do Windows

PROMPT: Redimensionar a janela funciona mas causa bastante stutter por uns segundos, depois volta ao normal. Sabe o que pode ser a causa?

PROMPT: A troca de resolução não está funcionando corretamente, e eu acho que ela já não funcionava em OpenGL. No modo tela cheia, quando seleciono outra resolução nas configurações, a tela pisca preto e depois volta mas com a resolução nativa do monitor. Para usar de fato a resolução que foi selecionada, eu preciso sair do modo tela cheia e voltar, e só então o jogo fica com a resolução selecionada em tela cheia.

---

# Roadmap Vulkan: remoção do backend OpenGL

PROMPT: Ok, verifiquei tudo manualmente: Retrovisores funcionam, efeitos do sol como god rays e oclusão funcionam, os faróis iluminam corretamente na noite, os editores F4 e F5 estão funcionando, a splash screen com fade está funcionando e agora o redimensionamento e troca de resolução estão funcionando.

---

# Roadmap Vulkan: remoção do backend OpenGL

PROMPT: Remova o item das capturas do roadmap já que o OpenGL já foi removido. O que preciso fazer para validar o passo 5 e finalizar de vez a fase 3?

PROMPT: Rodei todo o roteiro. Tudo aparenta estar funcionando corretamente. O validacao.log foi criado na pasta bin/Debug/.

---

# Marco 3: física do ônibus com o Jolt

PROMPT: Posso implementar o marco 3 agora em vez do marco 1? Quero implementar o motor de física Jolt no ônibus, os outros marcos quero deixar ou para mais tarde ou para minha dupla. Antes de começar, algumas perguntas sobre a Jolt: qual o impacto de performance previsto? Queremos que o jogo seja acessível, e para isso ele precisa rodar bem em hardware mais fraco. Não queremos uma física super realista se isso significa sacrificar consideravelmente a performance do jogo. Ela aproveita bem multithreading para reduzir o gargalo na CPU? Dado esses novos requisitos, considere novamente se ela é uma boa opção para o projeto ou se existe alguma alternativa mais leve, preferencialmente pronta e com licença livre para uso, mas também algo feito por nós. Se o impacto na performance for relativamente baixo comparado com a implementação atual, podemos usar Jolt mesmo.

PROMPT: Vc mencionou colisão com outros objetos. Isso é bom, pode ser que precisaremos utilizar no futuro, mas por enquanto nós queremos manter a colisão com o meio fio do jeito que está. É possível implementar a Jolt e manter a colisão atual?

PROMPT: Ok comece a implementação da Jolt

---

# Motor, conversor de torque e câmbio automático do ônibus

PROMPT: Reescreva a lógica de aceleração do ônibus, modelando um motor real, com marchas. Faça o som das marchas acompanhar a rotação real do motor (acredito que, no momento, o RPM que o áudio usa é só uma simulação).

PROMPT: O resultado não ficou muito agradável. Se vc conseguir, tente usar dados reais do chassis, do motor e do câmbio. O chassis é um Volkswagen 17.230 EOD, que utiliza o motor MWM 6.12 TCE e a transmissão Eaton FSB-6406 A (vale a pena conferir se esses dados estão corretos). Caso não encontre algum dado exato para esse chassis, use uma estimativa mas me avise quais foram quando terminar de implementar. Implemente o câmbio manual, não um automático. Não quero que o ônibus ande sozinho com o freio solto pois não é um câmbio automático, e isso afeta a jogabilidade. Como o jogo é mais arcade, implemente uma embreagem automática, sem que o jogador precise acioná-la nas arrancadas, e a troca de marcha é feita automaticamente. No futuro haverá uma opção de transmissão manual se o jogador preferir, mas por enquanto foque no automático.

PROMPT: O som ta estranho quando estou numa subida. O jogo indica que está em quarta marcha, quando o giro chega a cerca de 1250~1350 RPM, o som parece ficar como se o motor estivesse sem carga, com o acelerador aberto, apesar de eu estar acelerando para vencer a subida. Não sei se isso é um artefato dos samples de áudio ou algo do código

PROMPT: Faça com que, quando o ônibus está numa subida ingreme, a troca de RPM se dá numa rotação maior, um pouco acima dos 2000 RPM. Em terreno plano, a troca de marcha fica mais perto dos 1800 RPM

PROMPT: Faça ele reduzir a marcha num RPM mais alto também. Do jeito que está, numa subida, o RPM do motor vai caindo e precisa chegar até 1100 RPM para reduzir. Faça com que, quando estiver numa subida e o RPM está caindo, quando chega em 1300 RPM ele já reduz para tentar manter a subida e não perder muita velocidade até cair para 1100 rpm

PROMPT: Quando o onibus colide com o meio fio, sua velocidade diminui drasticamente. O RPM cai para menos de 300 e ele tenta manter a mesma marcha, não reduz nem usa a embreagem, fazendo com que o som fique estranho enquanto o jogador não soltar o W ou sair do meio fio

---

# Suporte a controles

PROMPT: Implemente suporte a controles de XBox e outros genéricos.

---

# Renomeação da pasta do ônibus e texturas no Linux

PROMPT: Atualmente tem um bug que não permite que o jogo carregue a maioria das texturas do branquinho no Linux devido ao path conter letras maiusculas (tanto na pasta Texture quanto no nome dos arquivos de textura). Primeiro, quero que vc troque o nome da pasta de Texture para textures, para padronisar igual está nas outras pastas dentro de data/. E aproveite já que vc está mexendo em nome de pastas, troque o nome de "branquinho_v2" para apenas "branquinho" em todos as pastas e arquivos que possuem esse nome. Segundo, me dê sugestões de como podemos resolver o problema de case-sensitive no Linux. Uma solução que pensei seria renomear todos os arquivos para apenas minúsculas. Assim, fica o mesmo padrão em todos os arquivos do jogo. Porém, não sei exatamente o que aconteceria ao abrir o arquivo .blend no Blender. Acredito que todas as texturas que tiveram seu nome trocado deixam de funcionar no Blender, e não sei como posso resolver isso facilmente de maneira automática/automatizada, sem que eu precise consertar todas as referências. Essa é a minha única preocupação acerca dessa solução, se vc sabe que existe um jeito de resolver isso no Blender, prefira ela. Mas ainda assim, sugira outras possíveis soluções.

PROMPT: Renomeie todas as texturas para minúsculas e substitua o espaço por um underscore. O .mtl será gerado novamente quando eu re-exportar o modelo no Blender.

PROMPT: Faz sentido trocar tudo para SDL3? O que nós ganhamos com isso e o que perdemos? Qual o tamanho da mudança?

PROMPT: Quero trocar para SDL3 para poder usar Steam Input e poder rodar no Steam Deck. Faça um plano para portar tudo para SDL3, sem deixar "gambiarras" no caminho que vieram da GLFW. Me pergunte se alguma decisão importante precise ser feita, não assuma nada.

PROMPT: Don't commit anything, when you finish a step, stop and tell me and I will do the commit

PROMPT: Remove your co-author tag from the previous commit. You can keep working and committing, but don't add yourself as co-author. Use this rule in your .claude/settings.json

PROMPT: O jogo está em tela cheia borderless?

PROMPT: Mas a tela pisca quando eu troco de tela cheia ativada para desativada. Ou quando mudo o VSync

PROMPT: Investigue o assert do Jolt

PROMPT: Não é melhor usar o trem de força do Jolt?
