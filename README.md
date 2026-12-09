# Resident Evil 4 — port para Zeebo

Port experimental de **Resident Evil 4** para o **Zeebo** (BREW MP, ARM11 / OpenGL ES 1.0),
construído sobre o código recuperado do jogo do projeto [re4dc](https://github.com/lamb2k/re4dc)
de lamb2k (o RE4 de GameCube rodando no Dreamcast).

*Experimental Zeebo (BREW MP) port of Resident Evil 4, built on lamb2k's re4dc. Game data is not included.*

> **Estado:** build de teste. O jogo inicia, roda o motor recuperado e o renderer PVR → GLES 1.0;
> desempenho, memória e áudio ainda estão em validação no console. Detalhes em
> [`port/zeebo/README.md`](port/zeebo/README.md) e [`port/zeebo/INTEGRATION_STATUS.md`](port/zeebo/INTEGRATION_STATUS.md).

## Como está montado

O jogo não foi reescrito. O Dreamcast funciona como "plataforma virtual":

```
src/                código recuperado do jogo (GameCube): lógica, simulação
port/dreamcast/     camada Dreamcast do re4dc (renderer nativo, áudio, IO, módulos)
port/3ds/           API do KallistiOS reimplementada para ARM; o Zeebo reaproveita os
                    headers e a captura TA/mixer daqui (dependência do build)
port/zeebo/         o port para Zeebo: app BREW, fibras cooperativas, renderer TA → GLES 1.0,
                    VRAM/AICA virtuais, controle HID, pacote de dados game.zpk
build-recipe/       comandos gravados do build do Dreamcast, usados pelas ferramentas do Zeebo
```

## O que NÃO está no repositório

- **Dados do jogo** e imagens de disco: use o seu próprio disco convertido pelo re4dc
  (`tools/prepare_assets.py` gera o `game.zpk`).
- **Arquivos do SDK da Qualcomm**: `AEEAppGen.c`, `AEEModGen.c` e os headers HID
  (veja [`port/zeebo/vendor/hid/README.md`](port/zeebo/vendor/hid/README.md)).
- **Build assets privados do re4dc** (cabeçalhos gerados a partir dos dados do jogo, como
  `ps2leon_runtime_handpack.h` e `ganado_cast_runtime_lod.h`) e as saídas geradas
  (`port/zeebo/generated/`, `port/zeebo/DEVICE/`).

## Compilar

Resumo (passo a passo em [`port/zeebo/README.md`](port/zeebo/README.md)):

1. No host (Python 3): preparar as entradas do motor com `tools/check_engine.py`,
   `tools/link_engine.py` e `tools/prepare_vm_engine.py` dentro de `port/zeebo`.
2. Na VM com o BREW MP SDK, ARM GCC 4.9.3 e elf2mod: `port\zeebo\build_vm.cmd`.
3. Copiar `port/zeebo/DEVICE` para `fs:/mod` no Zeebo e o `game.zpk` para
   `fs:/mod/re4_zeebo/data/`. O log fica em `fs:/card0/log/re4_zeebo.log`.

## Créditos e licenças

- Port para Zeebo: DeFreen (Hardwarelandia)
- Camada ARM / 3DS usada como base: hardwarelandia.
- [re4dc](https://github.com/lamb2k/re4dc) de lamb2k — CC0 (ver [`LICENSE`](LICENSE));
  README original em [`README.re4dc.md`](README.re4dc.md).
- KallistiOS, pl_mpeg e SH4ZAM: ver [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
- [miniz](port/zeebo/vendor/miniz) (licença no próprio arquivo) e o stream de áudio
  adaptado do OpenLara ([`port/zeebo/OPENLARA_LICENSE.txt`](port/zeebo/OPENLARA_LICENSE.txt)).

Resident Evil é marca da Capcom. Projeto de fã, sem fins comerciais e sem relação com a Capcom
ou a Qualcomm.
