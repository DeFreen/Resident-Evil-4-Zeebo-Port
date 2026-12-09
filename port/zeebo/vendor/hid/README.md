# Headers HID do Zeebo (não incluídos)

O build espera aqui os headers da extensão HID do Zeebo (controle):

- `AEEHID.bid`
- `AEEIHID.h`
- `AEEIHIDDevice.h`
- `AEEHIDDevice_Joystick.h`

Eles são da Qualcomm, marcados como "Confidential and Proprietary", e por isso
não estão no repositório. Copie-os da sua instalação do SDK/extensão HID do Zeebo.

`AEEAppGen.c` e `AEEModGen.c` também não estão no repositório: copie-os do
BREW MP SDK (`sdk/src`) para `port/zeebo/`.
