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

PROMPT: Eu tenho uma branch com meio fio 3D, mas ainda não está funcionando, eu quero que o meio fio apareça sempre que tiver asfalto, no canto, então, afunde o asfalto uns 10cm para que o meio fio fique 10cm acima da borda do asfalto, como uma paredezinha. Mas, em cima, ele deve ser completamente rente ao relevo do entorno

---

# Meio-fio sobre a borda do asfalto com topo liso e nivelamento do entorno plano

PROMPT: Faça com que ele esteja acima do asfalto, com a borda final a borda final de onde o asfalto está, de forma que esteja melhor nivelado e não tão "bumpy", faça com que a parte de cima seja sempre lisa independente do terreno, lembre que o resto do terreno tem que ficar nivelado ao nível do meio fio a menos que seja uma subida ou descida

---

# Remoção de sobreposição em terreno baixo, corte nítido de grama e meio-fio só no asfalto escuro

PROMPT: Tem pontos de terreno mais baixos que está tendo overlap de grama por cima do asfalto. Além disso, o efeito de transição entre a textura do asfalto e da grama está fazendo a grama "vazar" para dentro do asfalto, tem como arrumar isso? Também, tire o meio fio de partes que não sejam asfalto escuro, o asfalto secundário (concreto) não deve ter meio fio. 
Responda, também, uma dúvida: se eu editar as áreas de asfalto no .psd, o meio fio vai se adaptar para acompanhar?