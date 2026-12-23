# gamescope-win (port Windows leve)

Adaptação inspirada no [ValveSoftware/gamescope](https://github.com/ValveSoftware/gamescope), recriada do zero em **C++ / D3D11 / DXGI** na branch [`port/windows-lowend`](../../tree/port/windows-lowend) com foco em **Windows 10/11**, **GPUs de entrada** e uso com **gamepad**.

> **Importante:** este projeto não é um port direto do compositor Linux (Wayland/DRM/Vulkan). Ele funciona como um overlay leve de captura e upscaling no estilo Magpie / Lossless Scaling.

## O que vem no pacote (GitHub Actions)

1. Acesse a aba **Actions** → workflow **Build Windows (Low-End)** → baixe o artefato **`winscope-windows-x64.zip`**.
2. Extraia os 3 arquivos na **mesma pasta**:
   - `winscope.exe` (compositor/upscaler CLI)
   - `winscope-launcher.exe` (interface gráfica escura com suporte a controle XInput)
   - `upscale.hlsl` (shader com 6 filtros + cena Demo Cubo 3D)

## Comparação com o Gamescope original

- **Já implementado / equivalente:** CLI (`-w/-h/-W/-H/-r/-F/-S/--sharpness/--profile/--monitor/--demo`), captura DXGI multi-monitor sem loop de espelho (`WDA_EXCLUDEFROMCAPTURE`), 6 filtros single-pass leves (`pixel`, `linear`, `cas`, `sgsr`, `fsr`, `nis`), 4 modos de escala (`fit`, `fill`, `integer`, `stretch`), modo baixa latência (`ALLOW_TEARING`), perfis (`entrada`, `media`, `topo`) e launcher nativo `.exe` com suporte a gamepad.
- **Ainda não implementado:** isolamento completo de sessão/janela, HDR/VRR avançado, shaders oficiais multi-pass em compute e remapeamento automático de cursor dentro de janelas escaladas.

## Uso pelo Launcher (Mouse, Teclado e Gamepad)

Abra **`winscope-launcher.exe`**:
- **D-Pad / Analógico Esquerdo (↑ ↓):** navegar entre perfis, opções e botões
- **D-Pad / Analógico Esquerdo (← →):** alterar algoritmo, modo, nitidez, resolução, FPS e atraso
- **LB / RB:** trocar perfil rapidamente (*Entrada / iGPU*, *Média / 1080p*, *Topo / 1440p*, *Retro / Pixel*)
- **A:** confirmar · **X:** Demo Cubo 3D · **Start:** Escalar agora · **B:** cancelar/sair

## Uso por linha de comando

```powershell
# Teste rápido com Cubo 3D
winscope.exe --profile entrada -F cas -S fit --sharpness 5 --demo

# Abrir um jogo diretamente
winscope.exe --profile media -w 1280 -h 720 -W 1920 -H 1080 -r 60 -F fsr -f -- "C:\Jogos\MeuJogo.exe"

Atalhos dentro do winscope.exe
F2: Alternar Demo 3D / Captura de tela
F3: Nitidez (0% / 35% / 65% / 100%)
F4: Zoom (1.0× / 1.5× / 2.0×)
F5: Trocar monitor
F6: Trocar upscaler (PIXEL → LINEAR → CAS → SGSR → FSR → NIS)
F7: Trocar modo de escala (FIT → FILL → INT → STRETCH)
F11 ou Ctrl+Alt+F: Tela cheia sem borda
ESC ou Ctrl+Alt+Q: Fechar
Código do port Windows mantido na branch port/windows-lowend (pasta win/).
