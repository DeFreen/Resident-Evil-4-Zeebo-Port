# Integração Zeebo — 2026-12-05

## Implementado

- Entrada real do jogo, 551 unidades C/C++14 compiláveis em ARM GCC 4.9.3.
- 33 módulos residentes com estado/aliases preservados; link estrito, sem
  `missing.o`, traps genéricos ou opções para ignorar símbolos não resolvidos.
- PVR virtual e parser TA ligados ao GLES10, com conversão de texturas e
  apresentação real de cenas. O launcher para de desenhar sobre os frames.
- Vblank/ASIC virtuais, KOS cooperativo, `/cd` ligado a `game.zpk`, Maple/HID,
  mixer AICA e MediaPCM. HOME=START; duplo HOME=sair.
- Inicializadores C++ executados na tarefa do jogo. Arena dimensionada depois
  das reservas de VRAM/AICA/vértices e do desconto da imagem carregada.
- Liberação de buffers gerenciados, áudio, contexto GLES e callbacks ao fechar.
- Receita VMware com entradas pré-processadas, response files, biblioteca do
  motor e normalização de COMDAT para o linker antigo. Nenhuma VM foi operada.

## Evidência

- Checagem completa dos fontes: 551 unidades aprovadas, zero falhas.
- Link ARM completo aprovado; a conversão `elf2mod` criou um MOD de checagem
  em `generated/engine-link`, sem substituir o módulo de DEVICE.
- ELF final com `ENGINE_LINKED=1`: text 3.812.452, data 536.124,
  BSS 1.925.960 bytes, total 6.274.536 (~5,98 MiB).
  Esta medição não inclui heap/GPU nem constitui uma prova dos 32 MiB.
- Runtime nativo: tarefas, timeout, mutex, semáforo, TLS, join/cleanup aprovados;
  4.959 leituras em 1.653 arquivos do pacote real aprovadas.
- As 551 entradas exportadas para a VM recompilaram e a biblioteca gerada
  passou pelo link estrito. Os 33 módulos usaram o script PowerShell real.
- O build final com `ENGINE_LINKED=1` e a biblioteca exportada também passou;
  `elf2mod` criou `generated/engine-link/complete-convert.mod`.
- Os logs da compilação final ficam em `generated/complete-build.log`,
  `generated/renderer-build.log`,
  `generated/engine-link-progress.log` e `generated/vm-recipe-build.log`.
  O relatório da receita exportada fica em `generated/engine-vm/verification.json`.

## Validação pendente no console

O usuário compila MOD/MIF na VMware e testa no Zeebo. Não foi observado boot,
título, sala ou gameplay desta versão; também não há medição de RAM total ou
FPS no hardware. O perfil reduz texturas/efeitos; não reproduz modifier volumes,
fog ou pós-efeitos. Save via VMU não foi implementado.

O alvo desta entrega é iniciar o jogo real para teste, substituindo a aplicação
que apenas validava serviços. Se houver falha, o log em
`fs:/card0/log/re4_zeebo.log` deve mostrar a última etapa alcançada.

## Correção do link na VMware

O SDK BREW passa todos os pré-requisitos normais do MOD (`$^`) ao linker.
`link.mk` foi retirado dessa lista e agora é dependência da biblioteca,
preservando a reconstrução quando a configuração muda. O script de memória
BREW é carregado explicitamente: `--default-script` é ignorado pelo GNU ld
quando os scripts de aliases são fornecidos com `-T`.

O comando do log da VM foi reproduzido com os 29 objetos ARM já compilados
e as duas correções. Link e conversão elf2mod passaram; evidência em
`generated/vm-link-fix/command.json`, `link.log` e `re4_vm_link.mod`.
Nenhuma VM foi operada e DEVICE não foi substituído por essa checagem.

## v0.5 — travamento em VIInit e rasterização 240p

O log do console chegou à entrada real, à arena de 8.007.680 bytes e a VIInit.
A próxima chamada de systemStartInit era VIWaitForRetrace: uma espera ocupada
impedia o retorno ao callback BREW que despacha o vblank virtual. A adaptação
Zeebo agora usa thd_sleep(1) nessa espera e nas duas esperas de vsync do loop
principal. As condições de avanço originais foram preservadas; não se inventa
um retrace para sair da espera. Fontes originais de Dreamcast/3DS não mudaram.

`check_retrace.py` executa a unidade VI gerada inteira com o scheduler/KOS real
e o contexto de teste Windows: duas esperas cedem ao host, duas IRQs completam
as esperas, o callback post-retrace funciona e as alocações são liberadas.
O novo log registra a primeira espera e sua retomada.

Rasterização e scissor/clear: 320×240, ampliados pela extensão Qualcomm antes
de o contexto EGL ficar current. O espaço lógico 640×480 foi preservado.
A escala é desabilitada na liberação do contexto. O consumo dos buffers
externos do driver não foi medido; resolução menor não é prova de RAM total.

As duas unidades alteradas recompilaram para ARM; a receita exportada recompilou
somente essas duas e passou pelo link estrito com os 33 módulos. elf2mod criou
`generated/engine-link/retrace-240p.mod` para checagem, sem substituir DEVICE.
Resultados em generated/retrace-{compile,test,brew,link,vm-recipe}.log.
O build installável continua sendo feito pelo usuário via build_vm.cmd na VM.
A correção v0.5 ainda não foi executada no console.

## v0.6 — reinício antes do primeiro quadro; teste silencioso

O console confirmou QCOM_scale=ON e retomada do retrace na v0.5. Avançou por
VI, GX, leituras de dados/fontes e criação de threads. O log terminou enumerando
aica_str.dat; não registrou a primeira cena TA nem um quadro apresentado. Isso
não identifica por si só a instrução ou causa exata do reinício.

A pedido do usuário, o perfil v0.6 desativa MediaPCM e a thread leitora de BGM,
preservando o driver do jogo e a progressão temporal dos canais. O mixer mudo
avança posições, fim/loop e envelope sem ler/decodificar amostras. A VRAM
virtual/AICA e os dados de jogo não foram removidos.

A enumeração escrevia logs síncronos repetidos no Card0. O logger agora cede
a cada 8 linhas ou 8 ms, depois de fechar o arquivo, somente numa tarefa apta
a ceder: nunca em IRQ ou seção crítica. Cada registro inclui uptime em ms.
Isso limita loops de logs sem esconder a etapa em que o programa para.

Foram corrigidos também dois caminhos de diagnóstico: dvd_read_safe ainda
formava um ponteiro em 0xA5000000 (VRAM Dreamcast); crash_screen usava OR entre
o endereço da VRAM virtual, alinhado a 32 bytes, e o offset. Ambos agora usam
base virtual + offset com checagem de limites. Nenhum desses riscos constitui
prova isolada da causa do reinício relatado.

Novos marcos identificam entrada/retorno de systemStartInit e systemRestartInit,
e a submissão da primeira cena TA antes de entrar no GLES. A renderização
continua em 320×240 com escala Qualcomm.

Verificações: quatro unidades ARM alteradas recompiladas, link estrito dos 33
módulos e receita exportada aprovados; testes reais de áudio silencioso,
scheduler/IRQ/seção crítica e retrace aprovados. elf2mod criou
`generated/engine-link/silent-v06.mod` para checagem, sem alterar DEVICE.
Logs: generated/silent-{compile,audio-test,runtime-test,retrace-test,brew,link,vm-recipe}.log.
A v0.6 ainda precisa ser compilada/instalada pelo usuário na VM e testada no Zeebo.

## v0.7 — modo silencioso sem a thread remanescente

O log da v0.6 terminou em 56.597 ms logo após criar re4dc-audio, antes do retorno
de SndInit e antes de apresentar uma cena. A saída PCM e a thread de BGM já
estavam desligadas, mas a thread do driver de 5 ms ainda era criada. O ponto
do log não prova sozinho se houve falha no callback, stack ou outra causa.

No perfil mudo, start_thread agora retorna sem criar qualquer worker. O
re4dc_audio_frame original já possui fallback quando g_thread é nulo, e esse
caminho foi preservado. O objeto ARM foi inspecionado: sem referência a
thd_create_ex, sem audio_main e sem g_thread_stack, com AXRegisterCallback e
re4dc_audio_frame presentes. Resultado em generated/no-worker-verification.

O detector de 30 s sem quadros só se arma depois que o contador PVR registra
uma apresentação; a carga inicial via BREW/Card0, que excedeu 50 s no log,
não é classificada como um travamento de gameplay. A detecção após o primeiro
quadro continua ativa. Foram acrescentados marcos BOOT: SndInit begin/complete.

As três unidades modificadas recompilaram para ARM e a receita da VM foi
atualizada. Link estrito dos 33 módulos e conversão elf2mod passaram, gerando
generated/engine-link/no-worker-v07.mod somente para checagem. Continua em
320×240, com o pacote existente. DEVICE não foi alterado por esse teste.
Não houve execução da v0.7 no Zeebo; a eliminação do reinício ainda requer
a compilação/instalação e o teste do usuário na própria VMware/console.


## v0.8 — acesso físico G2 reproduzido e removido

O log real da v0.7 passou por systemStartInit/systemRestartInit e parou antes
da primeira cena. A execução do ELF ARM com o pacote real reproduziu uma
escrita inválida em 0xA05F781C dentro de re4dc_audio_frame. O inline g2_lock
do header legado suspendia o DMA do Dreamcast; esse endereço não é memória
válida no Zeebo. O modo mudo ainda executa o driver por quadro, portanto
apenas desativar PCM/worker não eliminava esse acesso.

O gerador exporta overrides Zeebo de dc/g2bus.h e dc/fifo.h: mantém
irq_disable/irq_restore, remove acessos ao DMA físico e considera a FIFO
vazia no barramento virtual síncrono. Os fontes originais não foram alterados.
As unidades audio_aica.cpp e native_movie_stream.c foram recompiladas e suas
entradas pré-processadas da VM foram atualizadas.

Validação ARM com tools/check_arm_boot.py --renderer e Unicorn 2.1.4 local:
60 leituras do pacote real, 54 apresentações interceptadas, três chamadas
de desenho e uma textura enviada pelo parser/decodificador TA real; nenhuma
falha de memória até esse ponto. A cena com conteúdo contém glifos de UI.
O teste usa um receptor de chamadas IGL, não uma GPU: não prova que a imagem
aparece no Zeebo, nem mede FPS ou RAM total do hardware.
Antes/depois preservados em generated/arm-boot-before-g2 e
 generated/arm-boot-after-g2 (report.json e boot.log).
O teste opcional do host não é necessário para compilar na VMware.

Link estrito e receita exportada incremental passaram. ELF v0.8: text
3.808.116, data 536.036, BSS 1.809.352, total 6.153.504 bytes. elf2mod criou
 generated/engine-link/g2-v08.mod para checagem, sem substituir DEVICE.
Logs em generated/g2-{compile,brew,link,vm-recipe,final-build}.log.

Há uma tela de 320x240 e uma superfície EGL. O espaço lógico 640x480 do
jogo e buffers alternados não representam duas telas. Áudio continua mudo.
O usuário deve compilar build_vm.cmd incremental na VMware e instalar os
novos MOD/MIF. O pacote game.zpk não mudou. Boot e imagem desta v0.8 ainda
não foram observados no console.


## v0.9 — saída do título e trabalho repetido

A v0.8 mostrou o título no console; o usuário relatou reinício ao confirmar
Start. O log para em quality: titleExit e registra 10–13 FPS, caindo para cerca
de 5–6 nas rajadas de diagnóstico. Linhas sucessivas de log mostram pausas de
~50 ms. CPU 231% / GPU 0 são indicadores legados, não ocupação física.

cRoomJmp aceitava offsets positivos como ponteiros porque RE4_MEM_LO=1.
O override Zeebo usa Re4Memory_IsRAM nessa decisão. A função ARM real,
com módulo ligado em 0x02000000, mantém incorretamente os offsets 44/49/53
antes; depois transforma-os em ponteiros e não os realoca duas vezes.
Evidência em generated/arm-room-before e generated/arm-room-after.
O erro foi reproduzido; eliminar todo possível reinício ainda exige o console.

Otimizações, sem alterar AI, eventos ou colisão:
- Callback BREW de 33 ms para 1 ms. Mantidas quatro trocas cooperativas por
  callback e as esperas/vblanks do motor.
- Logs periódicos mais frequentes filtrados antes de acessar o Card0;
  transições/carregamentos/erros e PERF a cada cinco segundos são preservados.
- Hash completo da VRAM/paleta uma vez por textura por cena síncrona, com
  stride na chave. O conteúdo é revalidado na cena seguinte.
- Parâmetros GLES de textura enviados somente ao mudar filtro/wrap.
- Morton exato com máscaras e reuso do cálculo exato de w/depth para z igual.

O fixture executou o renderer ARM real em quatro cenas de 20 draws, alterando
VRAM e depois paleta: 80 draws e três uploads nas duas versões. CRCs de
vértices e pixels enviados iguais. Chamadas de sampler: 320 antes, 12 depois.
Isso não é FPS do Zeebo. Evidência em generated/arm-renderer-baseline e
 generated/arm-renderer-fixture. O IGL do teste é um receptor, não uma GPU.

Uma unidade do motor recompilada/exportada; 551 permanecem aprovadas.
Link estrito de 33 módulos e receita VM incremental passaram. elf2mod criou
 generated/engine-link/title-perf-v09.mod somente para checagem.
ELF: text 3.809.036, data 536.788, BSS 1.810.920, total 6.156.744 bytes;
não inclui toda memória externa do driver. O usuário compila MOD/MIF na VMware.
Logs generated/start-perf-{brew,link,vm-export,vm-recipe,final-link,cpu-link}.log.

check_brew.py --image-base liga uma cópia para diagnóstico ARM em endereço
não zero, sem mudar a base da receita BREW/VM. check_arm_boot.py --start usa
pulsos de controle para continuar sem VMU e escolher Novo Jogo; resultado
separado em generated/arm-start-after. Uma tela 320x240, áudio ainda mudo.
O próximo log do console deve mostrar RE4_ZEEBO v0.9 e PERF:.


A execução ARM com o pacote real e módulo em 0x02000000 passou por titleExit
(15.977 ms virtuais), entrou em GameTask (16.351 ms) e processou a primeira
imagem do vídeo r120s00 (16.487 ms). A execução foi encerrada após esse marco;
não completou os 60 passos adicionais previstos pelo harness, nem valida o
restante do vídeo ou gameplay. Não ocorreu acesso inválido registrado até o
marco. Evidência explícita de execução parcial em
 generated/arm-start-after/milestone.json e boot.log. O receptor GLES não
emula uma GPU. A comparação Morton também aprovou todas as 1.048.576
coordenadas 0..1023 x 0..1023 em generated/tests/morton/check.cpp.


## v0.10 — corrupção e bloqueio após a primeira imagem do vídeo

O novo log do usuário segue o caminho normal de introdução: r120s00.seq,
primeira imagem aos 80.071 ms, sem os erros de r120.dar da tentativa anterior.
O usuário viu magenta/verde, congelamento e reinício cerca de um minuto depois.
Não foi alterada a seleção de salas com base no log anterior.

Defeitos encontrados e corrigidos no gerador Zeebo:
- native_movie.cpp aplicava &0xffffff ao ponteiro m.tex. A VRAM do Zeebo é
  uma alocação, não a janela fixa do Dreamcast: PVR_YUV_ADDR recebe agora
  m.tex-PVR_RAM_BASE, com checagem de endereço. O conversor virtual escreve
  os macroblocos no mesmo offset que o renderer usa para a textura.
- re4dc_movie_play_until repetia iterate sem ceder ao host. Isso bloqueava os
  callbacks BREW de vblank/HID. O loop cede com thd_sleep(1) enquanto RUNNING;
  a espera bounded de retrace também cede. Estado/ordem dos eventos e status
  terminal do player são preservados.
- re4dc_missing acionava capture_missing, que lia ASIC_ACK_A em 0xA05F6900.
  No Zeebo, missing e HALT chamam Re4Engine_Fail, sem passar pelo diagnóstico
  físico. O app observa FAILED entre as quatro trocas de tarefas por callback,
  não despacha novos ticks/tarefas de jogo após falha, e fecha GLES para exibir
  o aviso via IDisplay. A marca FAILED antecede o log, que pode ceder.

Evidência ARM de controles negativos e positivos:
- tools/build_movie_fixture.py compila a unidade pré-processada real do player
  com acesso de teste ao seu estado. Cria cópias privadas da biblioteca/ELF;
  não altera a biblioteca nem as entradas da VM. Somente os dois defeitos são
  restaurados no controle before. O teste do loop modela início e uma sequência
  finita de 24 estados do decoder, com scheduler/KOS/contexto reais.
- generated/movie-test-before: bytes YUV no offset errado e 24 iterações em
  um único callback. generated/movie-test-after: bytes UYVY corretos (todas as
  linhas e padding, base propositalmente desalinhada de 8 MiB), 32 macroblocos,
  uma iteração no primeiro callback, retomada até EOF em 24 iterações.
- generated/terminal-test-before: leitura inválida 0xA05F6900 em
  re4dc_crash_screen_missing. generated/terminal-test-after: handler/engine
  failure reais numa tarefa KOS, estado FAILED, retorno ao host em uma troca.
  Teste usa diagnóstico de CPU, sem emular a GPU ou provar FPS.

Três unidades recompiladas, 551 aprovadas no relatório; link estrito e receita
exportada incremental aprovados. ELF final: text 3.808.476, data 536.828,
BSS 1.810.920, total 6.156.224 bytes. Conversão elf2mod aprovada para
 generated/engine-link/movie-v010.mod, sem substituir DEVICE. Logs em
 generated/movie-v010-{brew,link,vm-export,vm-recipe,final-link}.log.

A validação anterior v0.9 parou após a primeira imagem, portanto não cobriu
esse loop que agora é testado. O usuário compila a v0.10 na própria VMware e
testa no Zeebo; imagem do vídeo, estabilidade e primeira sala no console ainda
não estão aprovadas. game.zpk continua igual. 320x240, uma superfície, áudio mudo.


## v0.11 — SAT e ABI matemática na entrada em r100

O usuário confirmou o vídeo da v0.10, mas relatou reinício ao cortá-lo para
iniciar gameplay. O log carrega r100.dar (1.595.168 bytes de payload), pl00.drs
e wep02.drs e termina no segundo crescimento de cParts (resident=63648).

A execução ARM pelo fluxo completo New Game/skip reproduziu esse mesmo ponto:
leitura de 0x00005B90 em blkPolyLineCk+0x108, chamada por cSatBlock::lineOverlap.
O macro VALID_PTR de atari.cpp aceitava qualquer inteiro positivo (RE4_MEM_LO=1),
portanto cSat::blockInit tratava o offset next como ponteiro já realocado e
retornava sem converter a árvore. O override usa Re4Memory_IsRAM. Não foram
removidos polígonos nem alterados índices, percurso ou resultados de colisão.

Regressão na função ARM real: links relativos entre irmãos e filhos inline
permaneciam 128/64 antes; depois viram os ponteiros esperados. Uma segunda
inicialização não soma a base novamente. Evidência generated/sat-test-before,
 generated/sat-test-after e generated/sat-test-final.

A checagem de renderização revelou NaNs. O teste isolado de C_MTXLookAt para
câmera (0,0,5), up (0,1,0), alvo (0,0,0) também falhava. O fake_tgmath.h legado
chamava __frsqrte e __fabsf sem protótipos em C: retorno e argumentos eram
interpretados como int, incompatíveis com a ABI soft-float double/float das
implementações. O header preparado declara double __frsqrte(double) e
float __fabsf(float), com linkage C. A normalização e a câmera agora produzem
a identidade com translação z=-5 esperada. Projeção e valores conhecidos de
sqrtf/sinf/cosf/tanf foram conferidos. Evidência generated/math-v011 (falha)
e generated/math-v011-after (aprovado). As cinco unidades SDK afetadas foram
recompiladas/exportadas; 551 unidades permanecem aprovadas no relatório.

Ferramenta de CPU para esta investigação:
- imagem ligada em 0x02000000 para não confundir offsets com código em zero;
- backing de alocação em 0x20000000, com free/coalescência e limite de 32 MiB,
  separado das janelas TA/YUV do Dreamcast. A contabilidade real do port segue
  descontando imagem e reserva externa; isso não mede o consumo real da GPU;
- relógio virtual progride também em polling bounded. Não mede tempo de hardware;
- --host-decompress modela armazenamento com raw-deflate/CRC no host e copia os
  mesmos bytes do pacote. O parser/índice C continuam reais; esse modo não testa
  a descompressão C. Não altera RAM/buffers ou arquivos do console;
- --fast-room-test é só diagnóstico e pula logos pela titleExit real após
  card/title data. A conclusão da intro usa o status SKIP do chamador original.
  O resultado pelo frontend completo é separado do teste acelerado;
- o observador usa o símbolo real gameMainLoop. A tentativa inicial buscava
  gameMain e não podia reconhecer a chegada à gameplay; isso afetava só o teste.

Controle negativo completo: generated/room-full-storage-before reproduziu
0x5B90 após New Game/skip e o mesmo último log do console. O fluxo positivo
com matemática corrigida fica em generated/room-full-math-after. O IGL é um
receptor de chamadas; GPU, imagem e FPS continuam sem validação nesse teste.

Link estrito, receita exportada da VM e conversão elf2mod aprovados. Uma unidade
SAT e cinco unidades SDK mudaram; a biblioteca da VM foi atualizada. ELF final:
text 3.808.540, data 536.820, BSS 1.810.920, total 6.156.280 bytes. MOD de checagem:
 generated/engine-link/sat-math-v011.mod. DEVICE não foi substituído pelo teste.
Logs generated/sat-v011-*.log. O usuário compila na própria VMware e instala
MOD/MIF novos. game.zpk, tela única 320x240, modo mudo e controles permanecem.


## v0.12 — perfil 8 m / fog 4–8 m e avanço da primeira sala

Pedido: draw distance agressivo e neblina para esconder o corte.
re4_config.h fixa 8000 mm / 4000 mm. O override de option_rows.cpp limita só
re4dc_view_far (produtores de apresentação), antes dos testes de cluster/meshlet.
View._zfar, colisão, IA, eventos e simulação não mudaram.

Backend GLES: triângulos fog-table além de 8 m são descartados antes da busca de
texturas; cruzamentos são recortados em 1/w com UV perspectiva. Uma segunda
unidade de textura interpola o RGB final com a cor de fog, usando uma rampa
RGBA 2x1 (8 bytes). Alpha vem de PREVIOUS, preservando folhas/partículas.
Combiner/sampler são configurados uma vez; enable/cor só mudam quando necessário.
Não acrescenta outra passagem nem render target. Fundo usa a mesma cor do fog.
HUD/vídeo com fog desabilitado ficam intactos. PERF inclui far_culled.

O diagnóstico ARM v0.11 passou o defeito SAT e chegou à geometria real:
frame=450, model_bytes=350944, 22 uploads, sem NaNs. Encontrou então dois
bloqueios adicionais: readEmData recusava em12.drs (1100384 bytes) por heap
insuficiente; depois re4dc_pace_end esperava retrace sem ceder. As execuções
parciais estão marcadas diagnostic-status.json; não aprovam gameplay.

O override de pace.cpp conserva o prazo original e chama thd_sleep(1) na espera,
permitindo o callback BREW que fornece o vblank. No modo mudo, re4_platform.cpp
conserva 256 KiB do backing AICA (mailbox/driver e canais em 0x20000); amostras
sem consumidor não ocupam os outros 1,75 MiB. Endereçamento virtual de 2 MiB,
alocação de canais, registros e avanço do relógio permanecem. Com
RE4_ZEEBO_MUTE_AUDIO=0, volta o backing completo. O mixer não recebe um ponteiro
parcial. O orçamento total continua 32 MiB com reserva externa.

Testes ARM sem modelar aritmética (generated/v012-*), todos aprovados:
- distance: 5 draws; rejeição do triângulo todo distante; clip do cruzamento em
  8000; rampa 0 em 3000, 50% em 6000 e 100% na borda; HUD a 9000 preservado;
  alpha 128 da lista transparente intacto; combiner pós-textura e cap cedo 8000.
- silent-memory: 262159 B com alinhamento; readback de controle e G2;
  transferências em endereços de amostras não respaldados sem acesso inválido.
- renderer: 80 draws, 3 uploads; cache e invalidação VRAM/paleta aprovados.
- math e sat: matriz conhecida e links/segunda inicialização aprovados.

O diagnóstico tem --host-softfloat: aritmética finita padrão e sqrt são executadas
no host; matrizes, colisão, jogo e renderer continuam código ARM. Casos especiais
voltam às rotinas GCC. É serviço de teste, não código do produto nem prova de
performance/implementação soft-float. Matriz conhecida comparada à execução ARM
integral. --host-decompress e --fast-room-test conservam as limitações descritas.
GPU e imagem não são emuladas.

551 unidades aprovadas; option_rows e pace recompilados/exportados. Link estrito
33 módulos / 430 entradas e receita da VM aprovados. ELF final text=3810588,
data=536916, bss=1814024, total=6161528 B. Conversão elf2mod aprovada:
generated/engine-link/distance-v012.mod (6162204 B), sem substituir DEVICE.
game.zpk não mudou. Teste de entrada na sala registrado abaixo ao concluir.


Complemento final v0.12 (memória): a primeira tentativa ainda tinha apenas
0xB5740 livres para em12.drs (0x10CA60). O diagnóstico v012-room-start é um
controle negativo: um gameMainLoop alcançado, mas o recurso não carregava;
não aprova gameplay. O pvr_init nativo reservava bancos TA em VRAM apesar de
GLES consumir g_scene/g_staging na CPU. Isso baixava o pool de texturas para
2504 KiB sem corresponder a armazenamento usado pelo backend.

re4_pvr.cpp agora conserva os dois framebuffers lógicos, a capacidade lógica
TA e os buffers CPU reais; não duplica vertex/OPB/tile banks na VRAM. O backing
é 4 MiB, e os acessos YUV/decodificação/hash usam esse mesmo limite. Pool real
agora 2965504 B (antes, após init nativo: 2564096 B). Retira 4 MiB de alocação,
sem reduzir o espaço útil de texturas. No teste PVR, framebuffer+VRAM+captura+SQ
usaram 6881373 B, pool limitado/ciclo alloc-free aprovado. O orçamento externo
não foi reduzido. A arena do motor agora consegue reservar 13598720 B, em vez
de 9965568 B da tentativa só com áudio compacto.

O gerador também força table fog nos produtores 3D de native_ui.cpp quando o
perfil curto está ativo, inclusive salas cuja fog original estava desligada.
Desativações explícitas de screen/HUD/filme continuam no código. O shader
preserva a neblina preta autorada (fog density presente com RGB zero).

ps2_crc32 usa a implementação por tabela mz_crc32 já ligada ao port. CRC IEEE
não é removido/amostrado: os valores ARM coincidem com vazio, 123456789 e um
bloco determinístico de 65536 B. Evita o laço de oito bits por byte ao validar
pacotes grandes. Os verificadores e certificados restantes ficam ativos.

Versão final: 551 unidades, quatro unidades de motor atualizadas (option_rows,
pace, native_ui e native_static), além das correções SAT/SDK da v0.11. ELF final:
text=3809988, data=537972, bss=1809928, total=6157888 B. Receita VM relinkada.
Regressões finais generated/v012-verified-{vram,crc,distance,renderer,
silent-memory,sat,math,movie}: todas sem falha. O fixture de movie usa cópia
privada em generated/tests/movie-v012, preservando a evidência anterior;
UYVY/padding e 32 macroblocos conferidos, uma iteração no primeiro callback,
retomada até EOF (24 iterações). Sem GPU ou medição de FPS.


Entrega v0.12 para teste do usuário: receita final VM relinkada, 551 entradas;
elf2mod aprovado em generated/engine-link/re4-v012-ready.mod. DEVICE não foi
substituído pelo host: o usuário compila/instala na própria VMware.
O índice de textura usa shifts (dimensões TA são potências de dois) em lugar
de duas divisões por texel. CRCs de pixels e vértices, draw/upload counts das
regressões renderer e distance iguais antes/depois. ELF final: 6157872 B.

Integração parcial generated/v012-compact-room: em12.drs carregou; sem falha
de alocação; entrou em gameMainLoop e apresentou chamadas de cenário real
até frame 148 (384032 B de comandos de modelo nesse frame). O shader ativou
far=8000/fog_start=4000 e restavam 2548416 B no heap de origem. O teste foi
encerrado quando o usuário pediu finalizar para testar no console. A meta
interna de dez ticks não foi concluída; não se declara aprovação completa da
gameplay, da imagem, da estabilidade ou de FPS. O teste usa os serviços de
armazenamento/aritmética e bypass de frontend já descritos. A última mudança
de indexação foi validada por equivalência nas regressões, sem repetir boot.

## v0.13 — build preparada para o próximo teste no Zeebo

O log `E:/log/re4_zeebo.log` terminou em `SSOPEN type=1`: ao abrir a subscreen,
`subscreen_backing.cpp` tentou `malloc(2097152)` e falhou. A última medição de
RAM era 22645750/23202280 B (aprox. 544 KiB livres), enquanto o pool PVR virtual
reportava 2717888 B livres. O log não registra um evento de disparo; portanto,
não prova que o tiro causou a abertura da subscreen.

O gerador Zeebo agora desativa o caminho ARM que guarda o backing compactado
na heap e usa blocos `pvr_mem_malloc` do pool virtual, começando sem a falsa
reserva do segundo banco TA de 1 MiB. O caminho existente cresce em blocos,
reclama texturas de interface sem referência se necessário e devolve os blocos
ao fechar. A reserva continua contendo e restaurando os bytes vivos da área;
não foi ignorada a troca de estado do jogo.

O perfil render-only foi reduzido de 8 m / neblina 4–8 m para 4 m / neblina
1,5–4 m. As distâncias de colisão, IA e eventos não mudaram. Build marcada
v0.13.0; Class ID, 320×240, `-O2`, pacote e áudio mudo continuam iguais.

Esta versão ainda requer compilação na VMware e novo teste no Zeebo. FPS, a
abertura/fechamento da subscreen e o evento do tiro não foram validados nesta
alteração; não se promete que o corte de distância sozinho resolva o FPS baixo.

Preparação da receita concluída: subscreen_backing, option_rows e native_ui
recompilaram; o link estrito conservou 33 módulos/430 entradas e a receita da
VM compilou as três entradas alteradas. `check_brew.py --engine` também ligou o
ELF completo com `ENGINE_LINKED=1` (text 3810476, data 537972, BSS 1809928 B).
O host não substituiu MOD/MIF em DEVICE. A compilação incremental e o teste de
hardware continuam sendo feitos pelo usuário na VMware/Zeebo.
