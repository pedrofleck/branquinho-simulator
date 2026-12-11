# Guia de Posicionamento de Paradas e Objetos 3D (Editor Dual 2D + 3D)

O simulador **"Branquinho: Rota do Vale"** possui um sistema genérico de objetos de cenário (*props*) orientado a dados. Ele permite posicionar **paradas de ônibus** (`data/parada/parada.obj`), **pontes/barragens** (`data/ponte/barragem.obj`) e **qualquer outro modelo `.obj` futuro** sem precisar chutar coordenadas ou recompilar o código.

---

## 1. Como os Arquivos Funcionam Juntos

| Arquivo | Função |
| :--- | :--- |
| `data/terrain/props_catalog.txt` | **Catálogo de tipos de objetos** (`parada`, `ponte`, `banco`, `placa`, etc.), caminho do `.obj`, escala padrão, distância/modo de *snap* (`curb` ou `road`) e qual eixo do modelo alinha com a pista. |
| `data/terrain/props.txt` | **Lista de instâncias no mapa** (`id type world_x world_z y_offset rotation_y_deg scale`). Lido e salvo **tanto pelo Editor 2D quanto pelo Editor 3D**. |
| `tools/prop_editor_2d.py` | **Editor 2D (Opção 1)** sobre o mapa de satélite + asfalto com *snap* automático no meio-fio. |
| Simulador (`F4`) | **Editor 3D em tempo real (Opção 2)** dentro do jogo (WYSIWYG), com preview fantasma, colocação ao lado do ônibus e *hot-reload* (`F3`). |

> **Fluxo recomendado:**
> 1. Abra o **Editor 2D** (`python tools/prop_editor_2d.py`) para marcar todas as paradas do campus em poucos minutos clicando no mapa.
> 2. Salve (`Ctrl+S`).
> 3. Com o simulador aberto, aperte **`F3`** para recarregar na hora (sem reiniciar o jogo) e **`F4`** para fazer qualquer ajuste fino de altura, rotação ou distância da calçada.

---

## 1.1 Pré-requisitos do Editor 2D (Python)

O Editor 2D precisa de **Python 3** (testado com 3.14) e de duas bibliotecas externas:

| Pacote | Uso |
| :--- | :--- |
| `numpy` | Cálculos de SDF / *snap* do asfalto (também usado por `tools/normalize_asphalt.py`) |
| `pillow` (`PIL`) | Leitura dos splatmaps / foto de satélite e desenho do mapa |

A interface usa `tkinter`, que já vem com o instalador oficial do Python para Windows (não precisa instalar via `pip`).

Instale as dependências uma única vez, na raiz do repositório:
```powershell
python -m pip install numpy pillow
```

> A janela pode levar uns **20 segundos** para aparecer na primeira abertura, enquanto o editor carrega o mapa e calcula o asfalto.

---

## 2. Opção 1 — Editor 2D de Mapa (`tools/prop_editor_2d.py`)

Execute na raiz do repositório:
```powershell
python tools/prop_editor_2d.py
```

### Recursos Principais
- **Snap Automático ao Meio-Fio (`G`)**: ao passar o mouse ou clicar perto de uma via asfaltada, o editor projeta o ponto exatamente para fora do meio-fio (usando o `curb_offset` configurado) e calcula a rotação para a frente do objeto ficar **virada para a pista**.
- **3 Camadas Visuais**:
  - *Satélite + Asfalto* (foto de satélite com a malha normalizada do asfalto destacada);
  - *Apenas Satélite*;
  - *Splatmap (Materiais)*.
- **Postes de referência**: exibe os postes de `data/terrain/lightpoles.txt` em amarelo para você não colocar uma parada em cima de um poste.

### Controles do Editor 2D
| Controle / Atalho | Ação |
| :--- | :--- |
| **Roda do Mouse** | Zoom centrado no cursor |
| **Botão Direito / Meio + Arrastar** (ou `Espaço + Arrastar`) | Mover o mapa (Pan) |
| **`1`** | Modo **Colocar**: clique esquerdo adiciona o objeto ativo no mapa |
| **`2`** | Modo **Selecionar / Mover**: clique esquerdo seleciona e arrasta (com *snap* se ligado) |
| **`Ctrl + Clique Esquerdo`** | Seleciona um objeto existente mesmo estando no modo Colocar |
| **`G`** | Liga/desliga **Snap ao Meio-Fio** |
| **`Q` / `E`** | Gira `+15°` / `-15°` |
| **Setas (`←` `→` `↑` `↓`)** | Move o objeto selecionado (`0.5 m`, ou `0.1 m` com `Shift`) |
| **`F`** | Inverte `180°` |
| **`S`** | Re-encaixa o objeto selecionado no meio-fio mais próximo |
| **`D`** | Duplica o objeto selecionado |
| **`Delete` / `Backspace`** | Remove o objeto selecionado |
| **`Ctrl + Z`** | Desfaz a última alteração |
| **`Ctrl + S`** | Salva em `data/terrain/props.txt` |
| **`F5`** | Recarrega `data/terrain/props.txt` do disco |
| **Lista lateral** | Clicar em um item centraliza a câmera nele |

---

## 3. Opção 2 — Editor 3D Dentro do Simulador (`F4`)

Dentro do simulador:
- Aperte **`F4`** para ligar/desligar o **Editor 3D**.
- O editor salva automaticamente em `data/terrain/props.txt` a cada alteração e mantém histórico de **Desfazer (`Z`)**.

### Modo A: Posicionamento com Câmera Livre (`F11`)
1. Aperte **`F11`** para entrar na Câmera Livre (use **`F10`** se quiser enxergar a foto de satélite no chão).
2. Voe com **`W A S D`**, **`Espaço`** (sobe), **`X`** (desce) e segure **`Shift`** para voar devagar (modo precisão).
3. O preview verde semitransparente acompanha o cursor do mouse sobre o terreno (encaixando no meio-fio se `G` estiver ligado).
4. **Clique Direito** (ou **`Enter`**) coloca o objeto no local do preview.
5. **Clique Esquerdo rápido** seleciona um objeto já existente (arrastar o mouse continua girando a câmera normalmente).

### Modo B: Posicionamento Dirigindo o Ônibus (`B`)
1. Dirija o ônibus normalmente e estacione exatamente onde os passageiros devem embarcar.
2. Com o editor ativo (**`F4`**), aperte **`B`**: o objeto é colocado automaticamente **à direita do ônibus** (alinhado à porta/meio-fio) e salvo em `props.txt`.

### Tabela Completa de Atalhos do Editor 3D
| Tecla / Mouse | Ação |
| :--- | :--- |
| **`F4`** | Liga / desliga o Editor 3D |
| **`F3`** | **Hot-reload** de `props.txt`, `lightpoles.txt` e `trees.txt` (funciona a qualquer momento, mesmo com editor desligado) |
| **`F9`** | Mostra / oculta rótulos `#ID` (postes e props) |
| **`[`** / **`]`** ou **`1`–`9`** | Troca o tipo de objeto ativo no catálogo |
| **`G`** | Liga / desliga **Snap ao Meio-Fio** |
| **Clique Direito** / **`Enter`** | Coloca objeto na posição do preview (Câmera Livre) |
| **`B`** | Coloca objeto ao lado direito do ônibus |
| **Clique Esquerdo** / **`Tab`** | Seleciona **qualquer prop, poste ou árvore** sob o cursor / cicla entre itens próximos |
| **`Q` / `E`** (segurar) ou **Scroll** | Gira o objeto selecionado ou o preview (`Shift` = giro fino) |
| **`F`** | Inverte `180°` |
| **Setas (`←` `→` `↑` `↓`)** | Move o objeto selecionado no plano horizontal (`Shift` = passo fino) |
| **`-` / `=`** | Diminui / aumenta a escala (`±0.05`) |
| **`PageUp` / `PageDown`** | Sobe / desce o `y_offset` (`±0.05 m`, útil em calçadas inclinadas) |
| **`Home`** | Reseta escala e offsets para o padrão do catálogo |
| **`Delete` / `Backspace`** | Remove o objeto selecionado |
| **`Z`** | Desfaz a última alteração |
| **`F2`** ou **`Ctrl + S`** | Força salvamento manual em `props.txt` |

---

## 3.1 Selecionando e Editando Postes e Árvores (2D e 3D)

Tanto no **Editor 2D** (`Mover/Sel (2)` ou `Ctrl + Clique Esquerdo`, dando zoom para ver as árvores) quanto no **Editor 3D** (`F4`, com **Clique Esquerdo** na Câmera Livre ou **`Tab`**), você pode selecionar **qualquer parada/ponte (`props.txt`), qualquer poste (`lightpoles.txt`) ou qualquer árvore (`trees.txt`)**:
- **Mover**: use as **Setas** (`←` `→` `↑` `↓`, ou `Shift + Setas` para ajuste fino) ou arraste no Editor 2D.
- **Girar / Escalar / Apagar**: use `Q`/`E`/`F`, `-`/`=` (ou o painel lateral no 2D) e `Delete`/`Backspace` (com `Z` / `Ctrl+Z` para desfazer).
- As alterações são salvas nos respectivos arquivos (`props.txt`, `lightpoles.txt` ou `trees.txt`) e **`F3`** recarrega todos eles ao mesmo tempo no simulador.

---

## 4. Como Adicionar Novos Objetos 3D ("Modo Engine")

Para adicionar qualquer novo objeto (ex.: bancos, placas, lixeiras, prédios pequenos) sem alterar nenhuma linha de C++ ou Python:

1. **Exporte no Blender como `.obj` + `.mtl`**:
   - Eixo vertical: **Y Up**, frente alinhada a um eixo cardinal (`-Z`, `+Z`, `+X` ou `-X`).
   - Origem `(0, 0, 0)` na base do objeto (nível do chão).
   - Coloque as texturas na pasta do `.obj` (ex.: `data/banco/textures/...`) e exporte o `.mtl` com caminhos relativos.
2. **Adicione uma linha em `data/terrain/props_catalog.txt`**:
   ```text
   # type  obj_path               scale  y_off  curb_off  front_axis  w     d     color_hex  snap_mode
   banco   data/banco/banco.obj   1.00   0.00   1.10      -Z          1.80  0.65  #4CAF50    curb
   ponte   data/ponte/barragem.obj 1.00 -0.98   0.00      +X          5.75 10.00  #607D8B    road
   ```
   - `front_axis`: informe qual eixo local do `.obj` alinha com a normal da pista (`+Z`, `-Z`, `+X` ou `-X`).
   - `curb_offset`: distância em metros para fora do meio-fio (em `curb`) ou deslocamento lateral a partir do centro da pista (em `road`).
   - `footprint_w` e `footprint_d`: largura (X local) e comprimento (Z local) em metros para o retângulo do Editor 2D.
   - `snap_mode`: `curb` (padrão, fora do meio-fio / calçada) ou `road` (segue o centro/interior do asfalto, ideal para pontes — inclusive ao usar `B` com o ônibus).
3. **Pronto!** O novo tipo aparece automaticamente no dropdown do Editor 2D e na lista (`[` / `]` ou `1`–`9`) do Editor 3D ao abrir o simulador.

---

## 5. Dicas Práticas
- Se uma parada ficar levemente enterrada ou flutuando na borda de uma rampa, selecione-a no Editor 3D e ajuste com **`PageUp` / `PageDown`**.
- Se o modelo ficar de costas para a rua, aperte **`F`** para inverter `180°` (ou ajuste `front_axis` no `props_catalog.txt`).
- Como `props.txt` é texto simples (`id type world_x world_z y_offset rotation_y_deg scale`), você também pode revisar ou fazer backup do arquivo facilmente no Git.
