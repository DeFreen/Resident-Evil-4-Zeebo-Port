# re4dc 3DS: notas para portar para outra plataforma (ex.: Zeebo)

Este documento descreve como o port de 3DS está montado, o que é específico do 3DS (e precisa ser trocado), o que
é reaproveitável e as lições aprendidas no hardware real. Escrito para servir de base a um port de teste para o
Zeebo (ou qualquer console ARMv6 / OpenGL ES).

## Visão geral

O jogo não foi reescrito para o 3DS. A cadeia é:

```
src/                         código recuperado do jogo (GameCube), simulação / lógica
port/dreamcast/game/         camada da plataforma Dreamcast (renderizador nativo, áudio, IO, módulos)
        │  usa a API do KallistiOS (KOS): threads, PVR (GPU do DC), AICA (som), GD-ROM, maple (controle)
        ▼
port/3ds/kos3ds/             a API do KOS reimplementada sobre o 3DS (libctru + citro3d)
port/3ds/include/            headers do KOS (kosinc), overrides e o pre-include re4dc_3ds_pre.h
port/3ds/build.py            replay da build do Dreamcast com clang (ARM11) + ld.lld + 3dsxtool
```

Ou seja: o Dreamcast é a "plataforma virtual". Para portar para outra máquina, o caminho mais curto é reescrever
só `port/3ds/kos3ds` (a camada KOS) para a nova plataforma, mantendo tudo acima dela.

## Como a build funciona

1. O Makefile do Dreamcast é a fonte de verdade (knobs, headers gerados, lista de unidades). Ele foi executado
   uma vez com um toolchain falso que só grava os comandos: o resultado está em `build-recipe/` neste pacote
   (`log.txt` com os comandos, `obj/` com os headers gerados, `recipe*.txt` com os knobs).
2. `port/3ds/build.py` lê esses comandos, troca as flags do SH-4 pelas do ARM e compila com clang 18:
   `--target=armv6k-none-eabi -mfloat-abi=hard -mfpu=vfpv2 -mtp=soft`, tipos inteiros de 32 bits como `long`
   (igual ao devkitARM).
3. Linka com ld.lld usando `port/3ds/3dsx-lld.ld` e empacota com 3dsxtool.
4. Caminhos de entrada ficam em `port/3ds/toolchain.json` (`record_dir`, `out_dir`, `sysroot`). Ajuste para a
   sua máquina.

Flags obrigatórias (sem elas o jogo quebra de forma silenciosa):

- `-ftrivial-auto-var-init=zero -fno-strict-return`: o código recuperado lê variáveis locais não inicializadas
  de propósito (`PPC_REG`, os registradores de argumento do PowerPC). Sem isso o clang apaga caminhos inteiros.
- `.rodata` junto com `.data` no linker script: o jogo escreve em tabelas de strings.

## O que é específico do 3DS (trocar)

| Arquivo | Papel | Para outra plataforma |
|---|---|---|
| `kos3ds/launcher.cpp` | `main`, log no SD, thread de apresentação, vblank 60 Hz, vigia (`watch.txt`), console da tela de baixo, controles | ponto de entrada da plataforma, timer de vblank, entrada |
| `kos3ds/render.cpp` | lê o stream do TA (comandos da GPU do Dreamcast) e desenha com citro3d; fog de tabela, clip de guard band, crop 16:9 | backend gráfico novo (ver abaixo) |
| `kos3ds/shader/ta.v.pica` | shader de vértice: w = 1/z, profundidade logarítmica | no GLES 1.1 não há shader: ver dica abaixo |
| `kos3ds/texcache.cpp` | decodifica texturas da VRAM do PVR (twiddled, VQ, paletas, YUV) para os formatos em tiles do PICA, cache por conteúdo, mipmaps na CPU | trocar só a saída (formatos lineares GL) e o upload |
| `kos3ds/pvr.cpp` | VRAM do PVR emulada em RAM, captura do TA (double buffer), store queues, conversor YUV | reaproveitável quase inteiro |
| `kos3ds/aica_mix.cpp` | chip de som AICA em software (PCM16/8, ADPCM, pitch, volume, pan, envelope), mixado no ndsp | trocar só a saída (ndsp → API de áudio da plataforma) |
| `kos3ds/misc.cpp` | registradores AICA/G2, comandos do driver KOS, matriz XMTRX, vblank | reaproveitável |
| `kos3ds/disc.cpp` + `sdfs.cpp` | lê a imagem do disco (GDI, setores 2048/2352) do SD via FS:USER, ISO9660, cache de blocos de 4 MiB | trocar `sdfs.cpp` pela API de arquivos da plataforma |
| `kos3ds/thread.cpp` | threads do KOS sobre threads do 3DS, semáforos, genwait, "irq lock" | **o ponto mais delicado** (ver abaixo) |

## Dicas para o Zeebo (verificar na documentação da plataforma)

- **CPU:** a família ARM11 (ARMv6 + VFP) é a mesma do 3DS, então as flags de compilação devem servir quase sem
  mudança. Confirme o ABI de ponto flutuante (hard vs softfp) e o formato de executável que o SDK espera.
- **Threads:** o jogo depende de threads preemptivas do KOS (tarefas do jogo, áudio, stream de disco). Se a
  plataforma só oferecer um modelo cooperativo / orientado a eventos, `thread.cpp` precisa virar um agendador
  próprio (corrotinas com troca de contexto em assembly, um tick de timer forçando a troca). Avalie isso antes
  de qualquer outra coisa.
- **GPU sem shaders (OpenGL ES 1.1):** os vértices do TA já chegam em espaço de tela (x, y, 1/w). Para ter
  textura com correção de perspectiva no pipeline fixo, mande vértices homogêneos de 4 componentes
  (x·w, y·w, z·w, w) com matrizes identidade, onde w = 1/(1/w) do TA. A fog de tabela do PVR pode virar
  `GL_FOG` com a cor da tabela, ou mistura por vértice.
- **Texturas:** o `texcache.cpp` já faz todo o trabalho difícil (destwiddle, VQ, paletas, YUV). No GL basta
  gerar linear em vez do layout em tiles do PICA: troque `pica_index` por `y * w + x`.

## Lições do hardware real (3DS)

- **RunFast no VFP:** ligue flush-to-zero e default-NaN em toda thread (`k3ds_runfast` em `thread.cpp`). O
  código do SH-4 gera denormais o tempo todo, e o ARM11 manda cada um para software.
- **Prioridades:** o 3DS não alterna threads de mesma prioridade. Uma thread que roda sem dormir trava as outras
  para sempre. Toda thread de serviço (mixer de áudio, leitura de disco) precisa dormir em todo laço.
- **Mixer de áudio:** se a saída de áudio devolver buffers imediatamente, um laço sem `sleep` vira espera ocupada
  e trava o resto (bug real da v58 a v67).
- **IO:** o jogo lê os mesmos arquivos (`dc/tex.pak`, `dc/resident.bin`) centenas de vezes por segundo ao
  entrar numa sala. Cada leitura no cartão SD custa dezenas de ms. Use um cache de blocos em RAM (`disc.cpp`).
- **Log:** nunca grave o log linha por linha no cartão. Pré-aloque o arquivo para não forçar alocação de
  clusters a cada escrita.
- **Ponteiros:** o código do DC trata ponteiros como inteiros com sinal em vários lugares; veja `RE4_S32`,
  `RE4_REL`, `RE4_OTTAG` em `include/re4dc_3ds_pre.h` e `include/types.h` (faixa `RE4_MEM_LO/HI`).

## Estado atual (v69)

Funciona no Azahar: boot, título, New Game, cutscenes com vídeo e som, gameplay na vila, 16:9, áudio.
No 3DS Old real: menu e título a ~30 fps, cutscene quase fluida, áudio funcionando; a entrada na vila ainda
trava (leituras de disco muito lentas, investigação em andamento quando este pacote foi gerado).
Problemas conhecidos: o inventário e a chamada de rádio congelam o Azahar; textura da barra de vida.

## Créditos

Port 3DS por hardwarelandia. Baseado no re4dc de lamb2k (licença CC0, ver `LICENSE`). Dados do jogo e imagens de
disco não fazem parte deste pacote: use o seu próprio disco.
