# CHECKLIST — Branquinho: Rota do Vale

Estado da implementação em relação à [SPEC.md](SPEC.md). Atualizado em 2026-12-08, com base na leitura do código.

Legenda: ✅ feito · 🟡 parcial · ⬜ pendente

---

## 1. Requisitos da especificação

### Malhas poligonais complexas
- [x] ✅ Ônibus Mascarello Gran Midi com interior (`data/branquinho_v2`)
- [x] ✅ Cenário do Campus do Vale: prédios, pórtico e props (`props.txt`, `props_catalog.txt`)

### Transformações geométricas controladas pelo usuário
- [x] ✅ Condução com aceleração, frenagem, atrito e esterçamento proporcional à velocidade
- [x] ✅ Matrizes feitas à mão em `matrices.h`

### Câmeras
- [x] ✅ Orbit cam, com controle pelo mouse e retorno automático à traseira
- [x] ✅ Bumper cam (plano B previsto na seção "Limitações esperadas")
- [x] ✅ Câmera livre (debug, `F11`)
- [ ] ⬜ Dashboard cam (primeira pessoa no assento do motorista, com painel). Ver a seção 2.

### Instâncias de objetos
- [x] ✅ Árvores (`trees.txt`)
- [x] ✅ Postes (`lightpoles.txt`)
- [x] ✅ Props em geral

### Testes de intersecção
- [x] ✅ Colisão ônibus × cenário em `collisions.cpp`
- [x] ✅ Colisão nas paradas de ônibus
- [x] ✅ Checkpoints, que são as paradas de ônibus (`kRouteOrder` em `passengers.cpp`, com flag de ônibus na parada)

### Iluminação em todos os objetos
- [x] ✅ Iluminação por fragmento com difusa + especular, até 24 luzes pontuais
- [x] ✅ Iluminação dos postes (liga e desliga conforme a hora)
- [x] ✅ Faróis, lanternas e luz de freio do ônibus
- [x] ✅ Hora do dia, céu e sol
- [x] ✅ Vidros translúcidos
- [x] ✅ Névoa exponencial por distância sincronizada com o céu (`fog_density`)
- [x] ✅ Lens flare e raios de abertura
- [x] ✅ **Disney BRDF**. Implementado o Disney Principled BRDF completo em `shader_fragment.glsl` (Burley Diffuse + GTR2/GGX + Smith-GGX + Fresnel de Schlick + Clearcoat GTR1 + IBL analítico) com `metallic`, `roughness`, `clearcoat` e `clearcoat_gloss` explícitos em `bus_materials.cpp` e convertidos em `props.cpp`, além de Sol real do Campus do Vale com God Rays e Lens Flare.
- [x] ✅ **Espelhos retrovisores** (pedido pelo professor). Retrovisores externos esquerdo e direito com câmera traseira fixa renderizada em FBO e exibida no vidro com UV espelhado (`mirrors.cpp`). Funcionam em qualquer câmera quando o vidro está visível.

### Mapeamento de texturas
- [x] ✅ Texturas do ônibus por `map_Kd` e por material
- [x] ✅ Terreno com splatmaps de 8 materiais
- [x] ✅ Água animada, reflexiva e refrativa

### Movimentação com curva Bézier cúbica
- [ ] ⬜ Pedestres caminhando na calçada com Bézier cúbica. Não há pedestres nem Bézier no código. Os passageiros das paradas só esperam, embarcam e desembarcam.

### Animações baseadas em Δt
- [x] ✅ Cinemática, câmera, passageiros e água usam `glfwGetTime()`
- [x] ✅ Relevo: subida e descida (a suspensão lê a altura do terreno em cada roda e calcula pitch e roll, em `Bus::UpdateSuspension`)
- [x] ✅ Gravidade na rampa (`terrain_pitch`)
- [ ] ⬜ **Quebra-molas e desníveis pontuais**. Estão na SPEC (linha 82, "quebra-molas e desníveis de terreno"). Não encontrei nenhum quebra-molas, lombada ou degrau no código, no catálogo de props nem no terreno. A suspensão só reage ao relevo suave do heightmap.

### Funcionalidade extra obrigatória
- [x] ✅ **Sistema de partículas e fumaça nos pneus** (arrancadas, frenagens e curvas em alta velocidade + escapamento sutil). Implementado com billboards instanciados Option A+C em `particles.cpp` e `shader_smoke_*.glsl`.

---

## 2. Pendências em ordem sugerida

| # | Item | Obrigatório? | Observação |
|---|------|--------------|------------|
| 1 | ✅ Sistema de partículas e fumaça nos pneus | Sim (extra obrigatório) | Concluído (`particles.cpp` e `shader_smoke_*.glsl`) |
| 2 | Quebra-molas e desníveis | Sim (SPEC, física) | Pode ser feito como bump no heightmap ou como props com perfil de altura lido pela suspensão |
| 3 | ✅ Espelhos retrovisores | Sim (comentário do professor) | Concluído (`mirrors.cpp`, câmera traseira fixa em FBO nos retrovisores externos) |
| 4 | Pedestres com Bézier cúbica | Sim | Caminho em Bézier cúbica, avanço por Δt e animação simples (limitação já aceita na SPEC) |
| 5 | ✅ Disney BRDF | Sim ("iluminação global") | Concluído (`shader_fragment.glsl`, `bus_materials.cpp`, `props.cpp`, `lighting.cpp`) |
| 6 | Dashboard cam | Não, desde que a Bumper cam fique como plano B | Escolher entre implementar ou documentar a Bumper cam no relatório |

---

## 3. Opcionais / melhorias

- [ ] ⬜ **Névoa volumétrica de verdade**. A névoa por distância atende ao pedido de forma básica. Um upgrade possível é névoa por altura (analítica, barata) ou raymarching no pós-processamento usando a textura de profundidade. Ambos funcionam em OpenGL 3.3.
- [ ] ⬜ Raios de luz volumétricos (god rays) nos postes e no sol
- [ ] ⬜ Dashboard cam completa, se a Bumper cam for considerada suficiente
- [ ] ⬜ Animação elaborada de pedestres e passageiros (esqueleto, ciclo de caminhada)
- [ ] ⬜ Fotografias reais do campus como texturas (a SPEC admite visual minimalista)
- [ ] ⬜ Sombras projetadas (shadow mapping)
