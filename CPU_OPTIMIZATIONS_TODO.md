# Otimizações Futuras de CPU e Draw Calls (Backlog)

Este documento reúne as otimizações de **CPU / submissão de draw calls** identificadas para o simulador **Branquinho**, mantidas em espera porque o gargalo atual está concentrado em **GPU** (fill-rate, amostragem de terreno e cálculo de luzes por fragmento).

## Quando vale a pena implementar estas otimizações

- Ao adicionar **muitos novos prédios/props** pesados no mapa.
- Se houver queda de FPS em **`Distancia de Visao = Todas`** ou no modo **Câmera Livre (`F11`)** por excesso de draw calls.
- Ao implementar **Shadow Mapping** (que adiciona mais uma passada de cena completa para o mapa de sombras).
- Quando o menu de configurações ou o modo **`F9` (IDs flutuantes)** tiverem muitos textos na tela ao mesmo tempo.

---

## 1. Frustum Culling para Props (Prédios), Postes e Árvores

### Problema atual
Atualmente, o descarte de objetos distantes é **puramente radial (360°)** ao redor do ônibus ou da câmera livre (`Props::Draw`, `Lighting::DrawLightPoles` e `DrawTreeForest`). Isso significa que prédios complexos e dezenas de postes **atrás da câmera** continuam sendo enviados à GPU em todas as passadas (retrovisores, reflexo planar da água e cena principal).

### Como implementar
1. **Extração dos 6 planos do Frustum (Gribb & Hartmann)**:
   - A partir da matriz `VP = projection * view` da passada atual (multiplicação simples `mat4 * mat4`, sem usar funções proibidas do GLM), extrair os 6 planos `(A, B, C, D)` diretamente das linhas de `VP` (em GLM column-major, a linha `r` é `(VP[0][r], VP[1][r], VP[2][r], VP[3][r])`):
     - Esquerda: `row3 + row0`
     - Direita: `row3 - row0`
     - Inferior: `row3 + row1`
     - Superior: `row3 - row1`
     - Near: `row3 + row2`
     - Far: `row3 - row2`
   - Normalizar cada plano dividindo por `length(vec3(A, B, C))`.
2. **Teste rápido por objeto**:
   - **Para Postes e Árvores**: usar **Sphere vs Frustum** (cada instância tem centro + raio delimitador fixo, ex.: `~8 m` para poste, `~12 m` para árvore). Se `dot(plane.xyz, center) + plane.w < -radius` para qualquer um dos 6 planos, descartar a instância.
   - **Para Props (Prédios)**: usar **AABB vs Frustum** (p-vertex) usando a bounding box transformada no mundo ou a esfera circunscrita da instância (`bbox_min`/`bbox_max` + escala).
3. **Atenção às múltiplas passadas**:
   - Cada passada deve testar contra o **seu próprio** frustum `VP`:
     - Passada dos retrovisores (`mirror_proj * mirror_view`)
     - Passada de reflexo da água (`projection * refl_view`)
     - Passada principal (`projection * view`)
     - Futuro Shadow Mapping (`light_proj * light_view`)

### Arquivos envolvidos e ganho esperado
- **Arquivos**: `cgvis-base-opengl/include/collisions.h` (ou utilitário de frustum), `cgvis-base-opengl/src/main.cpp`, `cgvis-base-opengl/src/props.cpp`, `cgvis-base-opengl/src/lighting.cpp`, `cgvis-base-opengl/src/scene.cpp`.
- **Ganho esperado**: redução de **~60% a 75%** nas draw calls e na geometria processada pelo vertex shader fora do campo de visão, mantendo o visual 100% idêntico.

---

## 2. Hardware Instancing nos Postes de Iluminação (`DrawLightPoles`)

### Problema atual
Enquanto as árvores já usam `glDrawElementsInstanced` (`DrawTreeForest` em `scene.cpp`), cada poste em `Lighting::DrawLightPoles` (`lighting.cpp`) ainda faz:
- 2 atualizações de `glUniformMatrix4fv(g_model_uniform, ...)`
- 2 lookups de string em `std::map<std::string, SceneObject>` (`DrawVirtualObject("pole_Cube")` e `DrawVirtualObject("light_Cube.001")`)
- 2 draw calls individuais por poste, repetidos até 3–4 vezes por frame (retrovisores, água e cena principal).

### Como implementar
O `shader_vertex.glsl` **já possui suporte a `use_instancing`** com matrizes por instância nos atributos `location 4..7`. Basta replicar o padrão de `DrawTreeForest`:
1. **Setup dos VAOs (1 vez após o carregamento do `lightpole.obj`)**:
   - Criar um `GLuint pole_instance_vbo` com capacidade inicial para `light_poles.size() * sizeof(glm::mat4)` (`GL_STREAM_DRAW`).
   - Anexar os 4 `vec4` da `mat4` nos locations `4, 5, 6, 7` com `glVertexAttribDivisor(loc, 1)` nos VAOs de `pole_Cube` e `light_Cube.001`.
2. **Coleta e envio das matrizes visíveis**:
   - Em `DrawLightPoles(cull_pos, max_dist)`: filtrar as instâncias visíveis (por distância e, se já implementado, pelo frustum) para um `std::vector<glm::mat4> visible_matrices`.
   - Se `selected_pole_index >= 0` (editor 3D ativo), pular esse único poste no lote instanciado e desenhá-lo separadamente com `prop_tint` laranja de destaque.
   - Fazer um único `glBufferSubData` (ou orphaning com `glBufferData(..., nullptr, GL_STREAM_DRAW)` + `glBufferSubData`) para o `pole_instance_vbo`.
3. **Desenho em 2 draw calls**:
   - Ligar `use_instancing = 1`.
   - `glUniform1i(g_object_id_uniform, LIGHTPOLE);` -> `DrawVirtualObjectInstanced("pole_Cube", count);`
   - `glUniform1i(g_object_id_uniform, LIGHTBULB);` -> `DrawVirtualObjectInstanced("light_Cube.001", count);`
   - Restaurar `use_instancing = 0`.
4. **Dica extra para `DrawTreeForest`**:
   - Hoje `g_TreeInstanceVBO` é re-enviado quando `(center, radius)` muda — como a passada de retrovisor usa raio `120 m` e a principal usa `350 m` (ou `0.0f`), o VBO das árvores é re-enviado todo frame. Usar **dois VBOs separados** (um para passadas reduzidas/espelhos e outro para a cena principal) ou só atualizar quando a câmera andar `> 5 m` elimina esses uploads repetidos.

### Arquivos envolvidos e ganho esperado
- **Arquivos**: `cgvis-base-opengl/include/lighting.h`, `cgvis-base-opengl/src/lighting.cpp`, `cgvis-base-opengl/src/scene.cpp` (para expor ou registrar o VAO de instancing).
- **Ganho esperado**: reduz dezenas/centenas de draw calls de postes para **2 draw calls fixas** por passada, eliminando também os lookups no `std::map` por poste.

---

## 3. Batching de Caracteres em `TextRendering_PrintString`

### Problema atual
Em `cgvis-base-opengl/src/textrendering.cpp`, a função `PrintStringRaw` / `TextRendering_PrintString` faz dentro do loop **para cada caractere individual**:
- `glEnable(GL_BLEND)` / `glBlendFunc(...)`
- `glPolygonMode(GL_FRONT_AND_BACK, GL_FILL)`
- `glDepthFunc(GL_ALWAYS)` / `glDepthFunc(GL_LESS)`
- `glBindBuffer` + `glBufferSubData` (24 floats)
- `glUseProgram(textprogram_id)` + `glBindVertexArray(textVAO)`
- `glDrawArrays(GL_TRIANGLES, 0, 6)`
- `glDisable(GL_BLEND)`

Quando há muitos textos na tela (Menu de Configurações, `F9` com vários IDs de postes/props, ou HUDs dos editores `F4`/`F5`), isso gera **centenas de draw calls minúsculas e trocas de estado** por frame.

### Como implementar
Manter exatamente a mesma assinatura pública das funções (`TextRendering_PrintString`, `TextRendering_PrintStringColored`, etc.) e alterar apenas o miolo de `PrintStringRaw`:
1. **Buffer em lote**:
   - Aumentar o tamanho inicial do `textVBO` em `TextRendering_Init()` para comportar um lote de até `kMaxCharsPerBatch = 256` caracteres (`256 * 24 * sizeof(float)` ≈ `24 KB`).
   - Em `PrintStringRaw`, usar um `static std::vector<float> batch_verts` (ou array fixo na stack) e acumular os `6` vértices `(x, y, s, t)` de cada glifo encontrado.
2. **Flush único por string (ou a cada 256 chars)**:
   - Configurar o estado OpenGL **uma única vez** antes do draw (`glEnable(GL_BLEND)`, `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)`, `glPolygonMode(GL_FRONT_AND_BACK, GL_FILL)`, `glDepthFunc(GL_ALWAYS)`, `glUseProgram(textprogram_id)`, `glBindVertexArray(textVAO)`).
   - Fazer um único `glBufferSubData(GL_ARRAY_BUFFER, 0, batch_verts.size() * sizeof(float), batch_verts.data())`.
   - Chamar `glDrawArrays(GL_TRIANGLES, 0, char_count * 6)`.
   - Restaurar `glBindVertexArray(0)`, `glUseProgram(0)`, `glDepthFunc(GL_LESS)`, `glDisable(GL_BLEND)`.

### Arquivos envolvidos e ganho esperado
- **Arquivos**: `cgvis-base-opengl/src/textrendering.cpp` (apenas 1 arquivo, zero impacto no restante do código).
- **Ganho esperado**: reduz ~20–50 draw calls por frase para **1 única draw call** por string, eliminando centenas de trocas de estado OpenGL quando menus, `F9` ou editores estão visíveis.

---

## Ordem recomendada caso precise aplicar no futuro
1. **Batching de texto** (`textrendering.cpp`) — mais simples, isolado em um único arquivo e zero risco.
2. **Hardware Instancing nos postes** (`lighting.cpp`) — reaproveita o pipeline já pronto das árvores.
3. **Frustum Culling** (`main.cpp` + `props.cpp` + `lighting.cpp`) — maior impacto quando houver muitos prédios/props ou Shadow Mapping.
