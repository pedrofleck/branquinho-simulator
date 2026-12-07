# Respostas aos Últimos 3 Prompts

---

## Prompt 1
> *"Tem um posicionador de props agora, tem como criar um objeto que seja invisível no mapa mas eu coloque somente a colisão nele para indicar que estou na parada? E eu possa adicionar como prop e no editor de prop ele seja visível"*

**Sim, dá perfeitamente — e a arquitetura atual do `PropManager` já está praticamente pronta para isso!**

Veja como fica limpo com o sistema que você já tem em [props.h](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/include/props.h), [props.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/props.cpp) e [props_catalog.txt](file:///c:/Dev/Repos/branquinho-simulator/data/terrain/props_catalog.txt):

---

### Como funciona na prática

1. **Criar um tipo novo no catálogo (`zona_parada`)**
   * Um `.obj` super leve (uma caixa/tapete retangular de 8 vértices, ex.: `data/zona_parada/zona_parada.obj`, com dimensões `12.0 m × 0.25 m × 3.2 m` centrada na origem).
   * Uma linha nova em [props_catalog.txt](file:///c:/Dev/Repos/branquinho-simulator/data/terrain/props_catalog.txt) com `snap_mode = road` (que já existe no seu código!) e uma flag opcional `editor_only`:
     ```text
     zona_parada  data/zona_parada/zona_parada.obj  1.00  0.00  0.00  -Z  12.00  3.20  #00E676  road  editor_only
     ```

2. **Visível nos Editores 2D e 3D, invisível no jogo**
   * **Editor 2D (`tools/prop_editor_2d.py`):** já lê `props_catalog.txt` automaticamente e vai desenhar `zona_parada` como um retângulo verde (`#00E676`) de `12 m × 3.2 m` sobre o asfalto para você posicionar, girar e escalar em frente a cada parada.
   * **Editor 3D (`F4`) vs. Jogo normal:** em `PropCatalogEntry` ([props.h](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/include/props.h#L39-L55)) adicionamos `bool editor_only = false;`.
     * Em `PropManager::Draw` ([props.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/props.cpp#L1462-L1476)):
       - Quando `!editor_active` (jogando normalmente): `if (cat.editor_only) continue;` $\rightarrow$ **100% invisível no mapa**.
       - Quando `editor_active` (`F4` ligado): desenha a caixa **semitransparente** (com `GL_BLEND` e `alpha ≈ 0.40f`, igual ao `DrawGhostPreview`), para você ver exatamente onde a área de colisão está na pista e ajustar com as setas, `Q/E` ou `B`.

3. **Colisão automática ligada ao `collisions.cpp`**
   * Sempre que `PropManager` carregar/recarregar (`F3`) ou editar `props.txt`, ele envia a lista de instâncias `zona_parada` (`id`, `ground_pos`, `rotation_y_deg`, `scale`, `footprint_w`, `footprint_d`) para `Collisions::SetBusStopZones(...)`.
   * Em [collisions.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/collisions.cpp), uma função `Collisions::CheckBusAtStop(...)` usa o **Slide 33 (Sistema de Coordenadas Canônico)** com `matrices.h`:
     - Transforma as 4 rodas do ônibus para o espaço local da `zona_parada` via `Matrix_Rotate_Y(-yaw_rad) * Matrix_Translate(-x, 0, -z)`.
     - Verifica se todas as 4 rodas estão dentro de `[-w/2 * scale, +w/2 * scale] × [-d/2 * scale, +d/2 * scale]`.
     - Verifica também se o ônibus está alinhado (via `dotproduct`) e parado (`|speed| < 0.15f`), retornando o `id` da parada ativa sem bloquear o movimento do ônibus.

---

### Vantagem dessa abordagem
Você ganha controle total em cada parada (inclusive se alguma baia for maior, menor ou em curva), consegue posicionar usando **`B`** (estacionando o ônibus no lugar exato e apertando `B` no `F4`) ou pelo **Editor 2D**, e tudo já salva em `props.txt` com `F3` hot-reload.

Quer que eu implemente isso agora?

---

## Prompt 2
> *"Ok, faça isso, de forma que seja 1,5x o tamanho do ônibus na horizontal e 1,5x na vertical o tamanho. Deixe visível no F4 mas invisível no jogo. Talvez, futuramente, tenha uma opção de ter uma marcação visível para a pessoa saber onde parar"*

Implementei o prop invisível **`zona_parada`** com **1,5x** as dimensões horizontais do ônibus (`3,78 m × 18,06 m`), visível no Editor 2D e no Editor 3D (`F4`), invisível no jogo normal e integrado ao sistema de colisões:

### O que foi criado e alterado
1. **Modelo 3D e Catálogo:**
   - [zona_parada.obj](file:///c:/Dev/Repos/branquinho-simulator/data/zona_parada/zona_parada.obj) e [zona_parada.mtl](file:///c:/Dev/Repos/branquinho-simulator/data/zona_parada/zona_parada.mtl): caixa retangular verde (`3.78 m × 0.20 m × 18.06 m`, equivalente a `1.5 × 2.52 m` na largura e `1.5 × 12.04 m` no comprimento).
   - [props_catalog.txt](file:///c:/Dev/Repos/branquinho-simulator/data/terrain/props_catalog.txt#L30): registrado como `zona_parada` com `snap_mode = road` e a nova flag `editor_only`.
2. **Visibilidade (`F4` vs. Jogo) e Sincronização:**
   - [props.h](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/include/props.h#L55) e [props.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/props.cpp#L1606-L1629): props com `editor_only` ficam ocultos no jogo normal (e sem rótulo `#ID`), mas aparecem semitransparentes (`alpha = 0.42`) quando o editor **`F4`** está ativo.
   - Já deixei `PropManager::SetShowStopZonesInGame(bool)` e `GetShowStopZonesInGame()` em [props.h](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/include/props.h#L95-L96) para quando você quiser ativar uma marcação visível opcional no jogo.
   - `PropManager::SyncBridgeColliders()` ([props.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/props.cpp#L232-L267)) sincroniza automaticamente todas as instâncias `zona_parada` com a física (inclusive no hot-reload `F3` e ao posicionar/editar no `F4`).
3. **Detecção de Parada (Slide 33 — Espaço Canônico):**
   - [collisions.h](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/include/collisions.h#L57-L70) e [collisions.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/collisions.cpp#L789-L868): `Collisions::CheckBusAtStop` verifica em `O(1)` por zona se as 4 rodas do ônibus estão dentro dos limites locais da `zona_parada` (`in_zone`), se o ônibus está alinhado (`aligned`) e se está parado (`|speed| < 0.15f`).
   - [bus.h](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/include/bus.h#L67) e [bus.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/bus.cpp#L492-L506): atualiza `g_Bus.stop_status` a cada frame e imprime no console quando o ônibus entra, para ou sai de uma parada.

### Verificação
- Compilado com `cmake --build build/opengl -j` com sucesso (`[100%] Built target main`, código de saída `0`).

### Como testar
1. Abra o jogo, aperte **`F4`**, selecione `zona_parada` (com `[` / `]` ou `9`) e posicione com **`B`** (ao lado/sobre o ônibus) ou com **`F11`** + clique direito no chão.
2. Aperte **`F4`** novamente para fechar o editor: a caixa verde desaparece, mas ao estacionar o ônibus sobre a área você verá o status no console (`Zona de Parada #ID: DENTRO DA ZONA` / `PARADO NA PARADA`).

---

## Prompt 3
> *"Adicione o seguinte: a cada parada, um contador de pessoas que estão lá, esse contador vai ser um ícone redondo flutuante com o número dentro, semi transparente, indicando quantas pessoas estão aguardando lá, e, no ônibus, o mesmo ícone com quantas pessoas estão dentro no momento. Futuramente, vou escrever a lógica para identificar quantas pessoas vão ter em cada parada dependendo do horário, mas, por hora, deixe tudo zerado, somente tendo esse indicador numérico"*

Implementei os ícones redondos flutuantes semitransparentes com contador numérico centralizado (iniciados em `0`) sobre cada parada (`parada`) e sobre o ônibus:

### O que foi implementado
1. **Renderização do ícone redondo (`badge`) em [textrendering.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/textrendering.cpp#L337-L448):**
   - Adicionado shader dedicado para círculos 2D com borda suavizada (`smoothstep`) e transparência (`GL_BLEND`), além do uniform `text_color` no shader de texto (preservando todo o texto preto existente).
   - `TextRendering_DrawPassengerBadge(...)` desenha o círculo semitransparente com borda clara e centraliza automaticamente o número dentro dele em branco.

2. **Contador em cada parada em [props.h](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/include/props.h#L68) e [props.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/props.cpp#L1687-L1747):**
   - `PropInstance::waiting_passengers` (iniciado em `0`).
   - `PropManager::SetStopPassengers(prop_id, count)` e `GetStopPassengers(prop_id)` para atualizar/ler futuramente conforme o horário.
   - `PropManager::DrawStopPassengerBadges(...)` projeta um ícone laranja semitransparente acima de cada `parada` próxima.

3. **Contador no ônibus em [bus.h](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/include/bus.h#L68) e [bus.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/bus.cpp#L561-L600):**
   - `Bus::passenger_count` (iniciado em `0`), com `SetPassengerCount(count)` e `GetPassengerCount()`.
   - `Bus::DrawPassengerBadge(...)` desenha o ícone azul semitransparente flutuando acima do ônibus nas câmeras `Orbit` / `Free` (e fixo no topo central na câmera `Bumper` para continuar visível ao dirigir).

4. **Chamada no loop principal em [main.cpp](file:///c:/Dev/Repos/branquinho-simulator/cgvis-base-opengl/src/main.cpp#L392-L394):**
   - Os ícones das paradas e do ônibus são desenhados após `g_AntiAliasing.EndScenePass()`.

### Verificação
- Compilado com `cmake --build build/opengl -j` com sucesso (`[100%] Built target main`, código de saída `0`).
