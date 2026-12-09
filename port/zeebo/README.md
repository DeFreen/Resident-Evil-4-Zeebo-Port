# RE4DC / Old 3DS → Zeebo

## Build v0.13 — culling agressivo e memória da subscreen

Perfil visual: cenário limitado a **4 m**, com neblina de **1,5 a 4 m**.
O helper de distância dos produtores visuais corta cedo os pacotes do cenário;
o backend também rejeita/recorta triângulos antes de preparar texturas. A
neblina mistura o RGB final texturizado com a cor da sala (ou tom de floresta),
em uma passagem GLES e com uma rampa 2x1. HUD, menus, vídeos e alpha original
ficam preservados. Ajustes em `re4_config.h`: `RE4_ZEEBO_DRAW_FAR` e
`RE4_ZEEBO_FOG_START`, em milímetros. Os valores também são incorporados às
entradas exportadas do motor; alterações posteriores exigem reexportar
`option_rows.cpp` e `native_ui.cpp`. Colisão, eventos e IA conservam suas
distâncias originais. O corte visual forte reduz a geometria enviada ao GLES;
o ganho de FPS ainda depende de medição no console.

O log mais recente chegou à subscreen tipo 1 e falhou ao reservar 2 MiB da RAM
do jogo, quando restavam cerca de 544 KiB. Nesta versão o backing compactado
usa o pool de VRAM virtual já reservado e pode liberar texturas de interface
sem referência; os blocos são devolvidos quando a subscreen fecha.

A build muda guarda 256 KiB de controle/registradores do áudio virtual em vez
de 2 MiB de amostras, liberando 1,75 MiB para o motor. O endereço virtual e os
tempos/canais continuam iguais. Com áudio ligado, volta o backing completo.
Também foi corrigida uma espera ativa em `re4dc_pace_end`, alcançada pela
primeira imagem da sala: agora cede ao BREW para o vblank avançar.

A VRAM emulada usa **4 MiB**. Os bancos TA são metadados: os comandos já
ficam nos buffers de captura/SQ da CPU. A reserva duplicada foi retirada da
VRAM, preservando os dois framebuffers lógicos e deixando **2.965.504 bytes**
para texturas (a inicialização nativa anterior deixava 2.564.096). O perfil
retém uma tela/superfície e a mesma resolução. O limite total de 32 MiB e a
reserva externa permanecem. Não exige refazer o pacote `game.zpk`.

A entrada real `re4dc_game_main`, os 33 módulos residentes e o renderer PVR →
GLES10 estão ligados ao aplicativo BREW. O caminho usa o código do jogo
recuperado; não depende de executar binários SH4/PPC nem de GLES11.

**Áudio desligado nesta build de teste** (`re4_config.h`): não abre MediaPCM,
não cria as threads de áudio/BGM e não decodifica amostras no mixer. O driver
do jogo avança pelo caminho por quadro já existente, e o relógio dos canais
continua avançando para preservar as esperas.
Essa opção já está incorporada nas entradas preparadas para a VM.

O Zeebo usa **uma única tela e uma única superfície EGL**. Buffers alternados
são quadros sucessivos dessa mesma tela, não uma segunda tela de 3DS.
O renderer rasteriza em **320×240**, com ampliação pela extensão
`EGL_QUALCOMM_surface_scale`. A projeção/TA continua no espaço lógico 640×480
do jogo, preservando o enquadramento e a interface. `VIInit: 640x480` no log é
a resolução lógica; `GLES: render=320x240 ... QCOM_scale=ON` confirma a escala.
Se a extensão falhar, o log avisa e a imagem permanece em 320×240 sem ampliação.

O backend inclui captura TA, geometria com perspectiva, depth, alpha/blend,
scissor, texturas lineares/twiddled/VQ/paleta/YUV, controle Maple via HID e
mixer AICA PCM/ADPCM com saída MediaPCM estéreo a 22050 Hz. Vblank e esperas
são alimentados pelo callback BREW e pelas tarefas cooperativas.

O usuário confirmou a cutscene funcionando na v0.10. A falha seguinte, ao
entrar em r100, foi reproduzida no ARM: a colisão tentava ler 0x00005B90 como
ponteiro. A v0.11 usa a RAM realmente pertencente ao módulo/às alocações para
distinguir ponteiros dos offsets SAT. blockInit volta a converter seus links;
a geometria e as regras de colisão permanecem as mesmas.

Foi corrigida também a ABI das intrínsecas C __frsqrte e __fabsf no header
matemático preparado para Zeebo. Sem declaração, o compilador tratava o retorno
como int e a câmera produzia NaNs. O teste ARM agora obtém a transformação de
câmera esperada. Cinco unidades C do SDK foram recompiladas e reexportadas.

Mantidas as correções de vídeo da v0.10, as otimizações anteriores e PERF:.
Os testes são de CPU e chamadas GLES interceptadas: imagem, estabilidade e
FPS desta versão ainda precisam ser confirmados no Zeebo. O pacote game.zpk
não mudou. A tela continua única, em 320×240, com áudio mudo para validação.

## Compilar na VMware

Abra o CMD da sua VM, na pasta compartilhada do projeto:

```bat
cd /d Z:\re4dc-3ds-port\re4dc\port\zeebo
build_vm.cmd
```

Se a pasta compartilhada usar outro caminho, ajuste somente o `cd`.
Depois da primeira compilação bem-sucedida:

```bat
build_vm.cmd incremental
```

Usa ARM GCC 4.9.3, ARM1136JF-S, ABI soft-float e `-O2`. O motor é compilado
pelas entradas C/C++14 preparadas em `generated/engine-check/vm-inputs`;
a VM não precisa de Python nem de acessar os caminhos D: do host. Não apague
`generated/engine-check/vm-inputs` ou `generated/engine-vm`: são entradas do build.
O clean do BREW não apaga esses arquivos nem o pacote de dados.

O script compila o motor e seus módulos, monta `re4_engine.lib`, e só então
compila e instala MOD/MIF em `DEVICE`. Ele recusa um build sem as entradas do
motor. Os overrides `BREWMP_PLATFORM`, `ARMCC` e `MAKE` são caminhos da VM.
O normalizador de COMDAT é compatível com PowerShell 2; o wrapper elf2mod prepara
uma cópia do ELF para remover metadados de relocações incompatíveis com o
conversor antigo. As instruções BX e as relocações úteis são preservadas.

## Instalação e controles

Copie o conteúdo de `DEVICE` para `fs:/mod`, preservando o layout gerado do MIF:

```text
fs:/mod/re4_zeebo/re4_zeebo.mod
fs:/mod/re4_zeebo/data/game.zpk
fs:/card0/log/re4_zeebo.log
```

Class ID: `0x06A29004`. O CIF/MIF declara acesso a arquivos e ao Card0.
O pacote já preparado é o mesmo; não precisa recriar os dados para esta build.
Direcional/analógico e botões chegam ao controlador Maple. HOME funciona como
START; dois toques distintos em até 400 ms fecham o aplicativo.

O início ainda faz os probes de pacote/tarefas e depois chama o motor. O log
identifica `ENGINE_LINK=LINKED`, a entrada real do jogo e o primeiro quadro TA
apresentado. Em caso de falha, envie `re4_zeebo.log` desta execução.
O probe de arquivo não implementa o save do RE4; a VMU permanece ausente.

## Perfil gráfico e memória

As texturas decodificadas são limitadas a 256 por dimensão, usam 16 bits e
cache de até 2 MiB. Há um buffer de cena de 1280 KiB e staging SQ separado,
VRAM virtual de 4 MiB e AICA virtual de 2 MiB. O renderer limita cada frame a
30 mil vértices e 2048 draws por lista. Modifier volumes/sombras PVR e
pós-efeitos não foram reproduzidos; a neblina simplificada está descrita no
perfil v0.13 acima.

O orçamento parte de 32 MiB e reserva 4 MiB para driver/serviços externos.
Desconta a imagem carregada e rastreia buffers, pacote, stacks e alinhamentos.
VRAM, AICA e vértices são reservados antes de dimensionar a arena do jogo.
Alocações que ultrapassam o orçamento falham explicitamente. A reserva externa
é uma estimativa; o total real, a fragmentação e a velocidade dependem do console.
Não há comprovação de caber em gameplay ou de alcançar 30 fps.

## Preparação de dados no host

```powershell
python tools/prepare_assets.py 'D:\Games\re4dc-3ds\disc\disc.gdi' 'DEVICE/re4_zeebo/data/game.zpk' --level 9
python tools/verify_package.py 'DEVICE/re4_zeebo/data/game.zpk' --compare 'D:\Games\re4dc-3ds\disc\disc.gdi' --report 'DEVICE/re4_zeebo/data/game.zpk.verified.json'
```

O conversor usa os 1.653 arquivos ISO9660 do disco convertido RE4DC. Não aceita
uma ISO original GC/Wii sem a conversão de assets do projeto. Usa blocos de
64 KiB, DEFLATE raw, deduplicação e CRC; leitura aleatória sem descomprimir o
disco inteiro na RAM. Blocos incompressíveis ficam crus.

## Verificações no host

```powershell
python tools/check_runtime.py
python tools/check_retrace.py
python tools/check_silent_audio.py
python tools/check_brew.py
python tools/check_engine.py -j 4
python tools/link_engine.py
python tools/prepare_vm_engine.py
python tools/check_vm_recipe.py
python tools/check_brew.py --engine
```

São ferramentas de preparação/checagem no host, não comandos da VMware.
`check_engine.py` recompõe as cópias C++14 e as entradas pré-processadas;
`prepare_vm_engine.py` atualiza a receita após mudanças no motor. Para alterações
no backend Zeebo, a compilação habitual continua sendo `build_vm.cmd` na VM.
Resultados e limitações estão em `INTEGRATION_STATUS.md`.

## Origem e licenças

Fontes originais do jogo/3DS permanecem separados. Captura TA e mixer adaptam
`port/3ds/kos3ds`; stream BREW reaproveita o backend OpenLara com seu aviso em
`OPENLARA_LICENSE.txt`. Miniz preserva a licença em `vendor/miniz`.
Os headers privados recuperados vieram do Build Assets oficial do RE4DC;
a origem e SHA-256 estão em `generated/build-assets/provenance.json`.
O stream KOS usa o commit fixado pelo projeto, registrado em
`generated/kos-sound/provenance.json`. Dados do jogo e saídas geradas ficam fora do Git.
